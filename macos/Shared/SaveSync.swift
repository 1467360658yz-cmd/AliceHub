// Adapted from ios/App/SaveSync.swift by macos/Scripts/port-pages.py
import CryptoKit
import Foundation
#if canImport(Darwin)
import Darwin
#endif
#if canImport(Security)
import Security
#endif

fileprivate struct SyncFileStamp: Codable, Equatable {
    var size: Int64
    var mtimeSec: Int64
    var mtimeNsec: Int64
    var ctimeSec: Int64
    var ctimeNsec: Int64
    var ino: UInt64

    static func read(at url: URL) -> SyncFileStamp? {
        var st = stat()
        guard fstatat(AT_FDCWD, url.path, &st, 0) == 0, (st.st_mode & S_IFMT) == S_IFREG else { return nil }
        #if canImport(Darwin)
        return SyncFileStamp(
            size: Int64(st.st_size),
            mtimeSec: Int64(st.st_mtimespec.tv_sec),
            mtimeNsec: Int64(st.st_mtimespec.tv_nsec),
            ctimeSec: Int64(st.st_ctimespec.tv_sec),
            ctimeNsec: Int64(st.st_ctimespec.tv_nsec),
            ino: UInt64(st.st_ino)
        )
        #else
        return SyncFileStamp(
            size: Int64(st.st_size),
            mtimeSec: Int64(st.st_mtim.tv_sec),
            mtimeNsec: Int64(st.st_mtim.tv_nsec),
            ctimeSec: Int64(st.st_ctim.tv_sec),
            ctimeNsec: Int64(st.st_ctim.tv_nsec),
            ino: UInt64(st.st_ino)
        )
        #endif
    }

    /// Guards against same-second edits on filesystems with 1-second ctime granularity.
    func isTrusted(nowSec: Int64) -> Bool {
        ctimeNsec != 0 || nowSec - ctimeSec >= 2
    }
}

/// Two-way mirror between Documents/Saves/<game> and
/// <sync folder>/<game>, where the sync folder is any folder the user picked in
/// Files (typically iCloud Drive). A file counts as changed only when its content
/// differs from the last synced version. Conflicting copies are left in place.
/// Ordinary deletions are not propagated.
final class SaveSync {
    struct Summary: Equatable {
        var pulled = 0
        var pushed = 0
        var conflicts = 0
        var skipped = 0
    }
    enum Failure: LocalizedError {
        case folderUnavailable, folderNotWritable, unsafePath, unreadableCloudFile, targetChanged, renameConflict, noSavesToExport, invalidBackupArchive, notAllSavesBackup, archiveTooLarge
        var errorDescription: String? {
            switch self {
            case .folderUnavailable: return hubText("无法访问同步文件夹，请在设置中重新选择。")
            case .folderNotWritable: return hubText("无法写入该文件夹（若是 LiveContainer 请开启 Fix File Picker 或直接个人自签；也可改用“导出/导入全部存档”）。")
            case .unsafePath: return hubText("同步文件夹中的存档路径不安全。")
            case .unreadableCloudFile: return hubText("云端存档暂不可读，请在“文件”中下载后重试。")
            case .targetChanged: return hubText("同步时存档已被修改，未覆盖该文件。请重试。")
            case .renameConflict: return hubText("同步文件夹中的存档不同或已有同名文件，未重命名。")
            case .noSavesToExport: return hubText("暂无可导出的存档。")
            case .invalidBackupArchive: return hubText("压缩包中未找到有效存档文件。")
            case .notAllSavesBackup: return hubText("此压缩包不是“导出全部存档”生成的备份（单款游戏存档请在对应游戏的“存档管理”中导入）。")
            case .archiveTooLarge: return hubText("存档压缩包超过 128 MB 上限，请在单款游戏的“存档管理”中分别导出，或前往“文件 → 我的 iPhone → AliceHub → Saves”直接备份。")
            }
        }
    }

    static let bookmarkKey = "hub.saveSync.bookmark"
    enum Mode: Equatable { case twoWay, uploadOnly }

    private let files = FileManager.default
    let local: URL
    let remote: URL
    let state: URL?
    private let documents: URL
    private let folder: URL
    private let localParts: [String]
    private let game: String
    private let beforeLocalChange: () throws -> Void

    init(game: String, documents: URL, folder: URL,
         state: URL? = nil, localDirectory: URL? = nil, beforeLocalChange: @escaping () throws -> Void = {}) {
        self.game = game
        self.documents = documents
        self.folder = folder
        let parts = MacPaths.saveComponents(for: localDirectory, name: game, root: documents)
        localParts = parts
        local = localDirectory ?? documents.appendingPathComponent(parts.joined(separator: "/"))
        remote = folder.appendingPathComponent(game)
        self.state = state
        self.beforeLocalChange = beforeLocalChange
    }

    private struct Snapshot {
        let data: Data
        let modified: Date
    }

    private enum WriteResult: Equatable { case written, sourceChanged, cancelled }

    private struct Record: Codable {
        var hash: String
        var conflict: [String]?
        var localStamp: SyncFileStamp? = nil
        var remoteStamp: SyncFileStamp? = nil
    }

    private struct Rename: Codable {
        let source: String
        let destination: String
        let hash: String
    }

    private static func digest(_ data: Data) -> String {
        SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }

    private func loadRecords() -> [String: Record] {
        guard let state, let data = try? Data(contentsOf: state) else { return [:] }
        return (try? JSONDecoder().decode([String: Record].self, from: data)) ?? [:]
    }

    private func saveRecords(_ records: [String: Record]) throws {
        guard let state else { return }
        try files.createDirectory(at: state.deletingLastPathComponent(), withIntermediateDirectories: true)
        try JSONEncoder().encode(records).write(to: state, options: .atomic)
    }

    /// iCloud Drive lists files that are not downloaded yet as ".<name>.icloud".
    private static func logicalName(_ name: String) -> String? {
        if name.hasPrefix("."), name.hasSuffix(".icloud"), name.count > 8 {
            return String(name.dropFirst().dropLast(7))
        }
        return name.hasPrefix(".") ? nil : name
    }

    private func canonical(_ url: URL) -> URL {
        var ancestor = url
        var suffix: [String] = []
        while !files.fileExists(atPath: ancestor.path), ancestor.path != "/" {
            suffix.append(ancestor.lastPathComponent)
            ancestor.deleteLastPathComponent()
        }
        return suffix.reversed().reduce(ancestor.resolvingSymlinksInPath().standardizedFileURL) {
            $0.appendingPathComponent($1)
        }
    }

    private func checkedURL(_ parts: [String], under root: URL) throws -> URL {
        var url = root
        for part in parts {
            guard !part.isEmpty, part != ".", part != "..", !part.contains("/") else { throw Failure.unsafePath }
            url.appendPathComponent(part)
            guard (try? files.destinationOfSymbolicLink(atPath: url.path)) == nil else { throw Failure.unsafePath }
        }
        let parent = canonical(root).pathComponents
        guard canonical(url).pathComponents.starts(with: parent) else { throw Failure.unsafePath }
        return url
    }

    private func coordinatedContents(of folder: URL, keys: [URLResourceKey]) throws -> [URL] {
        let coordinator = NSFileCoordinator()
        var coordError: NSError?
        var result: Result<[URL], Error> = .failure(Failure.folderUnavailable)
        coordinator.coordinate(readingItemAt: folder, options: .withoutChanges, error: &coordError) { coordinatedURL in
            result = Result {
                try files.contentsOfDirectory(at: coordinatedURL, includingPropertiesForKeys: keys)
            }
        }
        if let coordError { throw coordError }
        return try result.get()
    }

    private func scan(_ root: URL) throws -> Set<String> {
        guard files.fileExists(atPath: root.path) else { return [] }
        var result: Set<String> = []
        let keys: [URLResourceKey] = [.isDirectoryKey, .isSymbolicLinkKey]
        func visit(_ folder: URL, _ prefix: String) throws {
            for child in try coordinatedContents(of: folder, keys: keys) {
                guard let name = Self.logicalName(child.lastPathComponent) else { continue }
                let url = try checkedURL([name], under: folder)
                let values = try child.resourceValues(forKeys: Set(keys))
                guard values.isSymbolicLink != true else { throw Failure.unsafePath }
                if values.isDirectory == true && name == child.lastPathComponent {
                    try visit(url, prefix + name + "/")
                } else {
                    result.insert(prefix + name)
                }
            }
        }
        try visit(root, "")
        return result
    }

    private func snapshot(_ url: URL) throws -> Snapshot {
        let data = try Data(contentsOf: url)
        let modified = try url.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate ?? .distantPast
        return Snapshot(data: data, modified: modified)
    }

    private func stableLocalSnapshotWithStamp(_ url: URL) -> (snapshot: Snapshot, stamp: SyncFileStamp)? {
        guard let before = SyncFileStamp.read(at: url),
              let data = try? Data(contentsOf: url),
              Int64(data.count) == before.size,
              SyncFileStamp.read(at: url) == before else { return nil }
        let modified = Date(timeIntervalSince1970: TimeInterval(before.mtimeSec) + TimeInterval(before.mtimeNsec) / 1_000_000_000.0)
        return (Snapshot(data: data, modified: modified), before)
    }

    private func stableLocalSnapshot(_ url: URL) -> Snapshot? {
        stableLocalSnapshotWithStamp(url)?.snapshot
    }

    private func coordinatedStat(path: [String], under root: URL) throws -> SyncFileStamp? {
        let url = try checkedURL(path, under: root)
        let coordinator = NSFileCoordinator()
        var error: NSError?
        var result: Result<SyncFileStamp?, Error> = .failure(Failure.folderUnavailable)
        coordinator.coordinate(readingItemAt: url, options: .withoutChanges, error: &error) { coordinatedURL in
            result = Result {
                let target = try checkedURL(path, under: root)
                guard canonical(coordinatedURL).pathComponents == canonical(target).pathComponents else { throw Failure.unsafePath }
                return SyncFileStamp.read(at: coordinatedURL)
            }
        }
        if let error { throw error }
        return try result.get()
    }

    private func coordinatedReadWithStamp(path: [String], under root: URL) throws -> (snapshot: Snapshot, stamp: SyncFileStamp?) {
        let url = try checkedURL(path, under: root)
        let coordinator = NSFileCoordinator()
        var error: NSError?
        var result: Result<(Snapshot, SyncFileStamp?), Error> = .failure(Failure.folderUnavailable)
        coordinator.coordinate(readingItemAt: url, options: [], error: &error) { coordinatedURL in
            result = Result {
                let target = try checkedURL(path, under: root)
                guard canonical(coordinatedURL).pathComponents == canonical(target).pathComponents else { throw Failure.unsafePath }
                let snap = try snapshot(coordinatedURL)
                let st = SyncFileStamp.read(at: coordinatedURL)
                return (snap, st)
            }
        }
        if let error { throw error }
        return try result.get()
    }

    private func coordinatedRead(path: [String], under root: URL) throws -> Snapshot {
        try coordinatedReadWithStamp(path: path, under: root).snapshot
    }

    private func existingBytes(at url: URL) throws -> Data? {
        do { return try Data(contentsOf: url) }
        catch let error as CocoaError where error.code == .fileReadNoSuchFile || error.code == .fileNoSuchFile {
            let siblings = (try? files.contentsOfDirectory(atPath: url.deletingLastPathComponent().path)) ?? []
            guard !siblings.contains(".\(url.lastPathComponent).icloud") else { throw Failure.unreadableCloudFile }
            return nil
        }
    }

    private func coordinatedWrite(_ snapshot: Snapshot, path: [String], under root: URL, expected: Data?,
                                  isCancelled: () -> Bool, sourceStillMatches: () -> Bool = { true }) throws -> WriteResult {
        let url = try checkedURL(path, under: root)
        try files.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        let coordinator = NSFileCoordinator()
        var error: NSError?
        var result: Result<WriteResult, Error> = .failure(Failure.folderUnavailable)
        coordinator.coordinate(writingItemAt: url, options: .forReplacing, error: &error) { coordinatedURL in
            result = Result {
                guard !isCancelled() else { return .cancelled }
                let target = try checkedURL(path, under: root)
                guard canonical(coordinatedURL).pathComponents == canonical(target).pathComponents else { throw Failure.unsafePath }
                guard try existingBytes(at: coordinatedURL) == expected else { throw Failure.targetChanged }
                guard sourceStillMatches() else { return .sourceChanged }
                guard !isCancelled() else { return .cancelled }
                try snapshot.data.write(to: coordinatedURL, options: .atomic)
                try files.setAttributes([.modificationDate: snapshot.modified], ofItemAtPath: coordinatedURL.path)
                return .written
            }
        }
        if let error { throw error }
        return try result.get()
    }

    private func renameRecordPath(source: String, hash: String) -> [String] {
        [game, ".alicehub-renames", Self.digest(Data((source + "\n" + hash).utf8)) + ".json"]
    }

    private func renameSnapshot(at path: [String]) throws -> Snapshot? {
        let url = try checkedURL(path, under: folder)
        let placeholder = url.deletingLastPathComponent().appendingPathComponent("." + url.lastPathComponent + ".icloud")
        guard files.fileExists(atPath: url.path) || files.fileExists(atPath: placeholder.path) else { return nil }
        return try coordinatedRead(path: path, under: folder)
    }

    private func publishedRename(source: String, hash: String) throws -> Rename? {
        let path = renameRecordPath(source: source, hash: hash)
        guard let marker = try renameSnapshot(at: path) else { return nil }
        guard let rename = try? JSONDecoder().decode(Rename.self, from: marker.data) else {
            if let url = try? checkedURL(path, under: folder) {
                var coordError: NSError?
                NSFileCoordinator().coordinate(writingItemAt: url, options: .forDeleting, error: &coordError) { coordinatedURL in
                    try? files.removeItem(at: coordinatedURL)
                }
            }
            return nil
        }
        return rename.source == source && rename.hash == hash && rename.destination != source ? rename : nil
    }

    func rename(_ entry: SaveManager.FileEntry, named name: String, using manager: SaveManager) throws {
        let localTarget = try manager.destination(for: entry, named: name)
        let newName = localTarget.lastPathComponent
        guard entry.url.lastPathComponent != newName else { return }
        let parts = entry.path.split(separator: "/").map(String.init)
        let newParts = Array(parts.dropLast()) + [newName]
        let oldPath = [game] + parts
        let newPath = [game] + newParts
        let source = try checkedURL(oldPath, under: folder)
        let target = try checkedURL(newPath, under: folder)
        guard files.fileExists(atPath: source.deletingLastPathComponent().path) else {
            try manager.rename(entry, named: name)
            return
        }

        let coordinator = NSFileCoordinator()
        var error: NSError?
        var result: Result<Void, Error> = .failure(Failure.folderUnavailable)
        coordinator.coordinate(writingItemAt: source, options: .forMoving,
                               writingItemAt: target, options: .forReplacing, error: &error) { sourceURL, targetURL in
            result = Result {
                guard canonical(sourceURL) == canonical(try checkedURL(oldPath, under: folder)),
                      canonical(targetURL) == canonical(try checkedURL(newPath, under: folder)) else {
                    throw Failure.unsafePath
                }
                guard try existingBytes(at: targetURL) == nil else { throw Failure.renameConflict }
                guard let bytes = try existingBytes(at: sourceURL) else {
                    try manager.rename(entry, named: name)
                    return
                }
                var records = loadRecords()
                guard let base = records[entry.path], base.conflict == nil, Self.digest(bytes) == base.hash else {
                    throw Failure.renameConflict
                }
                try manager.rename(entry, named: name)
                let destination = newParts.joined(separator: "/")
                let markerPath = renameRecordPath(source: entry.path, hash: base.hash)
                let markerURL = try checkedURL(markerPath, under: folder)
                var published: (previous: Snapshot?, current: Snapshot)?
                do {
                    let rename = Rename(source: entry.path, destination: destination, hash: base.hash)
                    let marker = Snapshot(data: try JSONEncoder().encode(rename), modified: Date())
                    try files.createDirectory(at: markerURL.deletingLastPathComponent(), withIntermediateDirectories: true)
                    let markerCoordinator = NSFileCoordinator()
                    var markerError: NSError?
                    var publishResult: Result<(previous: Snapshot?, current: Snapshot), Error> = .failure(Failure.folderUnavailable)
                    markerCoordinator.coordinate(writingItemAt: markerURL, options: .forReplacing, error: &markerError) { coordinatedMarker in
                        publishResult = Result {
                            let verifiedMarker = try checkedURL(markerPath, under: folder)
                            guard canonical(coordinatedMarker).pathComponents == canonical(verifiedMarker).pathComponents else {
                                throw Failure.unsafePath
                            }
                            let previous: Snapshot?
                            if let existingMarkerBytes = try existingBytes(at: coordinatedMarker) {
                                let modified = try coordinatedMarker.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate ?? .distantPast
                                previous = Snapshot(data: existingMarkerBytes, modified: modified)
                            } else {
                                previous = nil
                            }
                            try marker.data.write(to: coordinatedMarker, options: .atomic)
                            try files.setAttributes([.modificationDate: marker.modified], ofItemAtPath: coordinatedMarker.path)
                            return (previous, marker)
                        }
                    }
                    if let markerError { throw markerError }
                    published = try publishResult.get()
                    coordinator.item(at: sourceURL, willMoveTo: targetURL)
                    try files.moveItem(at: sourceURL, to: targetURL)
                    coordinator.item(at: sourceURL, didMoveTo: targetURL)
                } catch {
                    if let published, let rollbackMarker = try? checkedURL(markerPath, under: folder) {
                        let rollbackCoordinator = NSFileCoordinator()
                        var rollbackError: NSError?
                        let options: NSFileCoordinator.WritingOptions = published.previous == nil ? .forDeleting : .forReplacing
                        rollbackCoordinator.coordinate(writingItemAt: rollbackMarker, options: options, error: &rollbackError) { coordinatedMarker in
                            guard let verified = try? checkedURL(markerPath, under: folder),
                                  canonical(coordinatedMarker).pathComponents == canonical(verified).pathComponents,
                                  (try? existingBytes(at: coordinatedMarker)) == published.current.data else {
                                return
                            }
                            if let previous = published.previous {
                                try? previous.data.write(to: coordinatedMarker, options: .atomic)
                                try? files.setAttributes([.modificationDate: previous.modified], ofItemAtPath: coordinatedMarker.path)
                            } else {
                                try? files.removeItem(at: coordinatedMarker)
                            }
                        }
                    }
                    try files.moveItem(at: localTarget, to: entry.url)
                    throw error
                }
                records.removeValue(forKey: entry.path)
                records[destination] = Record(hash: base.hash)
                try? saveRecords(records)
            }
        }
        if let error { throw error }
        try result.get()
    }

    @discardableResult func sync(mode: Mode = .twoWay, isCancelled: () -> Bool = { false }) throws -> Summary {
        var summary = Summary()
        guard !isCancelled() else { return summary }
        _ = try checkedURL(localParts, under: documents)
        _ = try checkedURL([game], under: folder)
        let mine = try scan(local)
        let theirs = try scan(remote)
        var identities: [String: String] = [:]
        for path in mine.union(theirs) {
            let identity = MacPaths.identity(local.appendingPathComponent(path))
            if let existing = identities[identity], existing != path { throw Failure.unsafePath }
            identities[identity] = path
        }
        var records = loadRecords()
        defer { try? saveRecords(records) }
        var backedUp = false
        var pendingRenames: [Rename] = []
        var reconciledRemote: [String: String] = [:]
        let syncNowSec = Int64(Date().timeIntervalSince1970)
        paths: for path in mine.union(theirs).sorted() {
            guard !isCancelled() else { break }
            if mode == .uploadOnly && !mine.contains(path) { continue }
            let parts = path.split(separator: "/").map(String.init)
            let localPath = localParts + parts
            let remotePath = [game] + parts
            let base = records[path]
            if mine.contains(path), theirs.contains(path),
               let base, base.conflict == nil, !base.hash.isEmpty,
               let cachedLocal = base.localStamp,
               let cachedRemote = base.remoteStamp {
                let source = try checkedURL(localPath, under: documents)
                if let currentLocal = SyncFileStamp.read(at: source),
                   currentLocal == cachedLocal,
                   currentLocal.isTrusted(nowSec: syncNowSec),
                   let currentRemote = try coordinatedStat(path: remotePath, under: folder),
                   currentRemote == cachedRemote,
                   currentRemote.isTrusted(nowSec: syncNowSec) {
                    reconciledRemote[path] = base.hash
                    continue
                }
            }
            let a: Snapshot?
            let localStamp: SyncFileStamp?
            if mine.contains(path) {
                let source = try checkedURL(localPath, under: documents)
                guard let pair = stableLocalSnapshotWithStamp(source) else {
                    summary.skipped += 1
                    continue
                }
                a = pair.snapshot
                localStamp = pair.stamp
            } else {
                a = nil
                localStamp = nil
            }
            let remotePair = theirs.contains(path) ? try coordinatedReadWithStamp(path: remotePath, under: folder) : nil
            let b = remotePair?.snapshot
            let remoteStamp = remotePair?.stamp
            if let a, b == nil, let base, let rename = try publishedRename(source: path, hash: base.hash) {
                guard Self.digest(a.data) == base.hash, base.conflict == nil else {
                    summary.conflicts += 1
                    continue
                }
                if mode == .twoWay { pendingRenames.append(rename) }
                continue
            }
            let pull: Bool
            if let a, let b {
                let localHash = Self.digest(a.data)
                let remoteHash = Self.digest(b.data)
                if localHash == remoteHash {
                    records[path] = Record(hash: localHash, localStamp: localStamp, remoteStamp: remoteStamp)
                    reconciledRemote[path] = localHash
                    continue
                }
                let localChanged = localHash != base?.hash
                let remoteChanged = remoteHash != base?.hash
                if base?.conflict != nil || (localChanged && remoteChanged) {
                    records[path] = Record(hash: base?.hash ?? "", conflict: [localHash, remoteHash])
                    summary.conflicts += 1
                    continue
                }
                pull = remoteChanged
            } else {
                pull = a == nil
            }
            if pull, let b {
                guard mode == .twoWay else { continue }
                if a != nil && !backedUp {
                    try beforeLocalChange()
                    backedUp = true
                }
                guard try coordinatedWrite(b, path: localPath, under: documents, expected: a?.data,
                                           isCancelled: isCancelled) == .written else { break }
                let hash = Self.digest(b.data)
                let updatedLocalStamp = (try? checkedURL(localPath, under: documents)).flatMap(SyncFileStamp.read(at:))
                records[path] = Record(hash: hash, localStamp: updatedLocalStamp, remoteStamp: remoteStamp)
                reconciledRemote[path] = hash
                summary.pulled += 1
            } else if let a {
                let hash = Self.digest(a.data)
                let result = try coordinatedWrite(a, path: remotePath, under: folder, expected: b?.data,
                                                  isCancelled: isCancelled) {
                    guard let source = try? checkedURL(localPath, under: documents),
                          let current = stableLocalSnapshot(source) else { return false }
                    return current.data.count == a.data.count && current.modified == a.modified
                        && Self.digest(current.data) == hash
                }
                switch result {
                case .written:
                    let updatedRemoteStamp = (try? coordinatedStat(path: remotePath, under: folder)) ?? nil
                    records[path] = Record(hash: hash, localStamp: localStamp, remoteStamp: updatedRemoteStamp)
                    summary.pushed += 1
                case .sourceChanged:
                    summary.skipped += 1
                case .cancelled:
                    break paths
                }
            }
        }
        for rename in pendingRenames {
            guard !isCancelled() else { break }
            var destinationPath = rename.destination
            var visited: Set<String> = [rename.source]
            while !theirs.contains(destinationPath), !mine.contains(destinationPath),
                  visited.insert(destinationPath).inserted, !isCancelled(),
                  let next = try publishedRename(source: destinationPath, hash: rename.hash) {
                destinationPath = next.destination
            }
            guard !isCancelled() else { break }
            guard let destinationHash = reconciledRemote[destinationPath] else {
                if records[destinationPath]?.conflict == nil { summary.conflicts += 1 }
                continue
            }
            let source = try checkedURL(localParts + rename.source.components(separatedBy: "/"), under: documents)
            let destination = try checkedURL(localParts + destinationPath.components(separatedBy: "/"), under: documents)
            if !backedUp {
                try beforeLocalChange()
                backedUp = true
            }
            guard !isCancelled() else { break }
            guard let current = stableLocalSnapshot(source), Self.digest(current.data) == rename.hash,
                  let target = stableLocalSnapshot(destination), Self.digest(target.data) == destinationHash else {
                summary.skipped += 1
                continue
            }
            try files.removeItem(at: source)
            records.removeValue(forKey: rename.source)
        }
        return summary
    }

    private func deleteRemoteIfUnchanged(path: String, records: inout [String: Record]) {
        guard let base = records[path], base.conflict == nil else {
            records.removeValue(forKey: path)
            return
        }
        let parts = path.split(separator: "/").map(String.init)
        let remotePath = [game] + parts
        guard let target = try? checkedURL(remotePath, under: folder),
              files.fileExists(atPath: target.deletingLastPathComponent().path) else {
            records.removeValue(forKey: path)
            return
        }
        let coordinator = NSFileCoordinator()
        var coordError: NSError?
        coordinator.coordinate(writingItemAt: target, options: .forDeleting, error: &coordError) { coordinatedURL in
            guard let verified = try? checkedURL(remotePath, under: folder),
                  canonical(coordinatedURL).pathComponents == canonical(verified).pathComponents else { return }
            guard let bytes = try? existingBytes(at: coordinatedURL) else { return }
            if Self.digest(bytes) == base.hash {
                try? files.removeItem(at: coordinatedURL)
            }
        }
        records.removeValue(forKey: path)
    }

    func delete(_ entry: SaveManager.FileEntry, using manager: SaveManager) throws {
        try manager.delete(entry)
        var records = loadRecords()
        deleteRemoteIfUnchanged(path: entry.path, records: &records)
        try? saveRecords(records)
    }

    func clear(using manager: SaveManager) throws {
        let existing = try manager.list()
        try manager.clear()
        var records = loadRecords()
        for entry in existing {
            deleteRemoteIfUnchanged(path: entry.path, records: &records)
        }
        try? saveRecords(records)
    }

    func conflictedPaths() -> [String] {
        loadRecords().compactMap { $0.value.conflict != nil ? $0.key : nil }.sorted()
    }

    func clearConflictsAfterLocalReplace(paths: Set<String>? = nil) {
        var records = loadRecords()
        var changed = false
        for (path, record) in records where record.conflict != nil {
            if let paths, !paths.contains(path) { continue }
            let parts = path.split(separator: "/").map(String.init)
            let remotePath = [game] + parts
            if let remoteSnapshot = try? coordinatedRead(path: remotePath, under: folder) {
                records[path] = Record(hash: Self.digest(remoteSnapshot.data))
            } else {
                records.removeValue(forKey: path)
            }
            changed = true
        }
        if changed { try? saveRecords(records) }
    }

    func resolveConflict(path: String, keepLocal: Bool) throws {
        let parts = path.split(separator: "/").map(String.init)
        let localPath = localParts + parts
        let remotePath = [game] + parts
        var records = loadRecords()
        if keepLocal {
            let source = try checkedURL(localPath, under: documents)
            guard let localSnap = stableLocalSnapshot(source) else { throw Failure.targetChanged }
            let remoteSnap = try? coordinatedRead(path: remotePath, under: folder)
            let hash = Self.digest(localSnap.data)
            let written = try coordinatedWrite(localSnap, path: remotePath, under: folder, expected: remoteSnap?.data,
                                               isCancelled: { false }) {
                guard let verified = try? checkedURL(localPath, under: documents),
                      let current = stableLocalSnapshot(verified) else { return false }
                return current.data.count == localSnap.data.count && current.modified == localSnap.modified
                    && Self.digest(current.data) == hash
            }
            guard written == .written else { throw Failure.targetChanged }
            records[path] = Record(hash: hash)
        } else {
            let remoteSnap = try coordinatedRead(path: remotePath, under: folder)
            let localURL = try checkedURL(localPath, under: documents)
            let localSnap = files.fileExists(atPath: localURL.path) ? stableLocalSnapshot(localURL) : nil
            if localSnap != nil {
                try beforeLocalChange()
            }
            let written = try coordinatedWrite(remoteSnap, path: localPath, under: documents, expected: localSnap?.data,
                                               isCancelled: { false })
            guard written == .written else { throw Failure.targetChanged }
            records[path] = Record(hash: Self.digest(remoteSnap.data))
        }
        try saveRecords(records)
    }
}

/// The user's chosen sync folder, kept as a security-scoped bookmark.
enum SaveSyncFolder {
    private static let queue = DispatchQueue(label: "io.github.alicehub.saveSync", qos: .userInitiated)

    static func enqueue(_ work: @escaping () -> Void) {
        queue.async { work() }
    }

    static var isConfigured: Bool { UserDefaults.standard.data(forKey: SaveSync.bookmarkKey) != nil }

    private static let folderIDKey = "hub.saveSync.folderID"

    private static func isPermissionOrReadOnlyError(_ error: Error) -> Bool {
        if let cocoa = error as? CocoaError {
            return cocoa.code == .fileWriteNoPermission
                || cocoa.code == .fileWriteVolumeReadOnly
                || cocoa.code == .fileReadNoPermission
        }
        let ns = error as NSError
        if ns.domain == NSPOSIXErrorDomain {
            return ns.code == Int(EACCES) || ns.code == Int(EPERM) || ns.code == Int(EROFS)
        }
        if let underlying = ns.userInfo[NSUnderlyingErrorKey] as? Error {
            return isPermissionOrReadOnlyError(underlying)
        }
        return false
    }

    /// Captures a security-scoped bookmark synchronously while the document picker's
    /// ephemeral sandbox extension is still active.
    static func captureBookmark(for url: URL) throws -> Data {
        let access = url.startAccessingSecurityScopedResource()
        defer { if access { url.stopAccessingSecurityScopedResource() } }
        var coordError: NSError?
        var coordinatedData: Data?
        NSFileCoordinator().coordinate(readingItemAt: url, options: .withoutChanges, error: &coordError) { coordinatedURL in
            coordinatedData = try? coordinatedURL.bookmarkData(
                options: .minimalBookmark,
                includingResourceValuesForKeys: nil,
                relativeTo: nil
            )
        }
        if let coordinatedData { return coordinatedData }
        do {
            return try url.bookmarkData(
                options: .minimalBookmark,
                includingResourceValuesForKeys: nil,
                relativeTo: nil
            )
        } catch {
            if isPermissionOrReadOnlyError(error) || (coordError.map(isPermissionOrReadOnlyError) ?? false) {
                throw SaveSync.Failure.folderNotWritable
            }
            throw error
        }
    }

    static func verifyWritable(at folder: URL) throws {
        let probe = folder.appendingPathComponent(".alicehub-write-probe-\(UUID().uuidString)")
        let coordinator = NSFileCoordinator()
        var coordError: NSError?
        var writeResult: Result<Void, Error> = .failure(SaveSync.Failure.folderNotWritable)
        coordinator.coordinate(writingItemAt: probe, options: .forReplacing, error: &coordError) { coordinatedURL in
            writeResult = Result {
                try Data().write(to: coordinatedURL, options: .atomic)
                try? FileManager.default.removeItem(at: coordinatedURL)
            }
        }
        if let coordError {
            throw isPermissionOrReadOnlyError(coordError) ? SaveSync.Failure.folderNotWritable : coordError
        }
        do {
            try writeResult.get()
        } catch {
            throw isPermissionOrReadOnlyError(error) ? SaveSync.Failure.folderNotWritable : error
        }
    }

    static func set(bookmark data: Data) throws {
        var stale = false
        let url = try URL(resolvingBookmarkData: data, bookmarkDataIsStale: &stale)
        let access = url.startAccessingSecurityScopedResource()
        defer { if access { url.stopAccessingSecurityScopedResource() } }
        guard folderExistsCoordinated(at: url) else { throw SaveSync.Failure.folderUnavailable }
        try verifyWritable(at: url)
        let stored: Data
        if stale, let refreshed = try? url.bookmarkData(options: .minimalBookmark, includingResourceValuesForKeys: nil, relativeTo: nil) {
            stored = refreshed
        } else {
            stored = data
        }
        UserDefaults.standard.set(stored, forKey: SaveSync.bookmarkKey)
        UserDefaults.standard.set(UUID().uuidString, forKey: folderIDKey)
    }

    static func set(_ url: URL) throws {
        let bookmark = try captureBookmark(for: url)
        try set(bookmark: bookmark)
    }

    private static func folderExistsCoordinated(at url: URL) -> Bool {
        var coordError: NSError?
        var exists = false
        NSFileCoordinator().coordinate(readingItemAt: url, options: .withoutChanges, error: &coordError) { coordinatedURL in
            var isDir: ObjCBool = false
            exists = FileManager.default.fileExists(atPath: coordinatedURL.path, isDirectory: &isDir) && isDir.boolValue
        }
        if exists { return true }
        var isDir: ObjCBool = false
        return FileManager.default.fileExists(atPath: url.path, isDirectory: &isDir) && isDir.boolValue
    }

    static func clear() {
        UserDefaults.standard.removeObject(forKey: SaveSync.bookmarkKey)
        UserDefaults.standard.removeObject(forKey: folderIDKey)
    }

    struct ConfigurationSnapshot: Equatable {
        let bookmark: Data?
        let folderID: String?
    }

    static func snapshot(defaults: UserDefaults = .standard) -> ConfigurationSnapshot {
        ConfigurationSnapshot(
            bookmark: defaults.data(forKey: SaveSync.bookmarkKey),
            folderID: defaults.string(forKey: folderIDKey)
        )
    }

    static func restore(_ snapshot: ConfigurationSnapshot, defaults: UserDefaults = .standard) {
        if let bookmark = snapshot.bookmark {
            defaults.set(bookmark, forKey: SaveSync.bookmarkKey)
        } else {
            defaults.removeObject(forKey: SaveSync.bookmarkKey)
        }
        if let folderID = snapshot.folderID {
            defaults.set(folderID, forKey: folderIDKey)
        } else {
            defaults.removeObject(forKey: folderIDKey)
        }
    }

    /// Replaces the sync folder from a pre-captured security-scoped bookmark and uploads
    /// existing local saves, restoring the previous bookmark and folder ID on any failure.
    @discardableResult
    static func replaceAndSyncAll(
        withBookmark bookmark: Data,
        documents: URL? = nil,
        support: URL? = nil
    ) throws -> SaveSync.Summary? {
        let previous = snapshot()
        do {
            try set(bookmark: bookmark)
            return try syncAll(documents: documents, support: support)
        } catch {
            restore(previous)
            throw error
        }
    }

    /// Replaces the sync folder and uploads existing local saves, restoring the previous
    /// bookmark and folder ID if saving the replacement or running the initial upload fails.
    @discardableResult
    static func replaceAndSyncAll(
        with folder: URL,
        documents: URL? = nil,
        support: URL? = nil
    ) throws -> SaveSync.Summary? {
        let previous = snapshot()
        do {
            try set(folder)
            return try syncAll(documents: documents, support: support)
        } catch {
            restore(previous)
            throw error
        }
    }

    /// Last synced versions, kept per folder so picking a new folder starts fresh.
    private static func state(game: String, support: URL?, documents: URL? = nil, localDirectory: URL? = nil) -> URL {
        let id = UserDefaults.standard.string(forKey: folderIDKey) ?? "default"
        let root = documents ?? MacPaths.root
        let parts = MacPaths.saveComponents(for: localDirectory, name: game, root: root)
        let key = MacPaths.scopedKey(game: game, components: parts)
        return (support ?? MacPaths.root.appendingPathComponent("Support"))
            .appendingPathComponent("save_sync/\(id)/\(key).json")
    }

    private static func make(game: String, folder: URL, documents: URL?, support: URL?, localDirectory: URL? = nil) -> SaveSync {
        let root = documents ?? MacPaths.root
        let manager = SaveManager(game: game, directoryURL: localDirectory, documents: root, support: support) { _, _ in }
        return SaveSync(game: game, documents: root, folder: folder, state: state(game: game, support: support, documents: root, localDirectory: localDirectory), localDirectory: localDirectory) { try manager.backup() }
    }

    static var displayName: String? {
        guard let data = UserDefaults.standard.data(forKey: SaveSync.bookmarkKey) else { return nil }
        var stale = false
        return (try? URL(resolvingBookmarkData: data, bookmarkDataIsStale: &stale))?.lastPathComponent
    }

    /// Runs work with the sync folder opened, or returns nil when none is configured.
    static func withFolder<T>(_ work: (URL) throws -> T) throws -> T? {
        guard let data = UserDefaults.standard.data(forKey: SaveSync.bookmarkKey) else { return nil }
        var stale = false
        let url = try URL(resolvingBookmarkData: data, bookmarkDataIsStale: &stale)
        let access = url.startAccessingSecurityScopedResource()
        defer { if access { url.stopAccessingSecurityScopedResource() } }
        guard folderExistsCoordinated(at: url) else { throw SaveSync.Failure.folderUnavailable }
        if stale {
            let refreshed = try url.bookmarkData(options: .minimalBookmark, includingResourceValuesForKeys: nil, relativeTo: nil)
            UserDefaults.standard.set(refreshed, forKey: SaveSync.bookmarkKey)
        }
        return try work(url)
    }

    /// Syncs one game's saves. Local files are backed up through SaveManager before
    /// the first one is overwritten.
    @discardableResult static func sync(game: String, mode: SaveSync.Mode = .twoWay,
                                       documents: URL? = nil, support: URL? = nil,
                                       localDirectory: URL? = nil,
                                       isCancelled: () -> Bool = { false }) throws -> SaveSync.Summary? {
        guard !isCancelled() else { return nil }
        return try withFolder { folder in
            try make(game: game, folder: folder, documents: documents, support: support, localDirectory: localDirectory).sync(mode: mode, isCancelled: isCancelled)
        }
    }

    static func rename(_ entry: SaveManager.FileEntry, named name: String, using manager: SaveManager,
                       documents: URL? = nil, support: URL? = nil) throws {
        let synced: Void? = try withFolder { folder in
            try make(game: manager.game, folder: folder, documents: documents, support: support, localDirectory: manager.directory)
                .rename(entry, named: name, using: manager)
        }
        if synced == nil { try manager.rename(entry, named: name) }
    }

    static func delete(_ entry: SaveManager.FileEntry, using manager: SaveManager,
                       documents: URL? = nil, support: URL? = nil) throws {
        let synced: Void? = try withFolder { folder in
            try make(game: manager.game, folder: folder, documents: documents, support: support, localDirectory: manager.directory)
                .delete(entry, using: manager)
        }
        if synced == nil { try manager.delete(entry) }
    }

    static func clear(using manager: SaveManager,
                      documents: URL? = nil, support: URL? = nil) throws {
        let synced: Void? = try withFolder { folder in
            try make(game: manager.game, folder: folder, documents: documents, support: support, localDirectory: manager.directory)
                .clear(using: manager)
        }
        if synced == nil { try manager.clear() }
    }

    static func conflictedPaths(game: String, documents: URL? = nil, support: URL? = nil, localDirectory: URL? = nil) -> [String] {
        guard isConfigured else { return [] }
        let stateURL = state(game: game, support: support, documents: documents, localDirectory: localDirectory)
        let dummy = URL(fileURLWithPath: "/")
        return SaveSync(game: game, documents: dummy, folder: dummy, state: stateURL, localDirectory: localDirectory).conflictedPaths()
    }

    static func clearConflictsAfterLocalReplace(game: String, paths: Set<String>? = nil,
                                                documents: URL? = nil, support: URL? = nil,
                                                localDirectory: URL? = nil) {
        _ = try? withFolder { folder in
            make(game: game, folder: folder, documents: documents, support: support, localDirectory: localDirectory)
                .clearConflictsAfterLocalReplace(paths: paths)
        }
    }

    static func resolveConflict(game: String, path: String, keepLocal: Bool,
                                documents: URL? = nil, support: URL? = nil,
                                localDirectory: URL? = nil) throws {
        let resolved: Void? = try withFolder { folder in
            try make(game: game, folder: folder, documents: documents, support: support, localDirectory: localDirectory)
                .resolveConflict(path: path, keepLocal: keepLocal)
        }
        if resolved == nil { throw SaveSync.Failure.folderUnavailable }
    }

    /// Uploads every game that has local saves.
    static func syncAll(documents: URL? = nil, support: URL? = nil) throws -> SaveSync.Summary? {
        let root = documents ?? MacPaths.root
        return try withFolder { folder in
            var total = SaveSync.Summary()
            for location in MacPaths.allSaveLocations(root: root) {
                let result = try make(game: location.syncName, folder: folder, documents: root, support: support, localDirectory: location.directory).sync(mode: .uploadOnly)
                total.pushed += result.pushed
                total.conflicts += result.conflicts
                total.skipped += result.skipped
            }
            return total
        }
    }

    struct ArchiveSummary: Equatable {
        let url: URL?
        let fileCount: Int
        let gameCount: Int
    }

    private struct AllSavesArchiveLocation: Codable {
        let syncName: String
        let components: [String]
    }

    private struct AllSavesArchiveManifest: Codable {
        let version: Int
        let kind: String
        let locations: [String: AllSavesArchiveLocation]?
    }

    static let allSavesManifestEntryName = ".alicehub-saves-backup.json"
    static let maxAllSavesArchiveBytes = 128 * 1024 * 1024

    private static func archiveFileSize(at url: URL, files: FileManager) -> Int? {
        if let size = try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize {
            return size
        }
        return (try? files.attributesOfItem(atPath: url.path)[.size] as? NSNumber)?.intValue
    }

    private static func validateRelativeSegments(_ raw: String) -> [String]? {
        let normalized = raw.replacingOccurrences(of: "\\", with: "/")
        guard !normalized.hasPrefix("/") else { return nil }
        let parts = normalized.split(separator: "/", omittingEmptySubsequences: false).map(String.init)
        guard parts.count >= 2 else { return nil }
        for part in parts {
            if part.isEmpty || part == "." || part == ".." || part.hasPrefix(".") || part == "__MACOSX" {
                return nil
            }
        }
        return parts
    }

    /// Exports all games' local saves under Documents/Saves into a single ZIP archive.
    /// Works without folder-picking permissions (e.g. LiveContainer or distribution resigns).
    static func exportAllSavesZip(
        documents: URL? = nil,
        to destination: URL? = nil,
        maxArchiveBytes: Int = SaveSyncFolder.maxAllSavesArchiveBytes
    ) throws -> ArchiveSummary {
        let files = FileManager.default
        let root = documents ?? MacPaths.root
        let locations = MacPaths.allBackupSaveLocations(root: root)
        guard !locations.isEmpty else { throw SaveSync.Failure.noSavesToExport }

        let keys: [URLResourceKey] = [.isDirectoryKey, .isSymbolicLinkKey, .contentModificationDateKey, .fileSizeKey]
        var entries: [SaveZip.StreamEntry] = []
        var games: Set<String> = []
        var locationMetadata: [String: AllSavesArchiveLocation] = [:]
        var totalBytes = 0

        func visit(_ directory: URL, _ prefix: [String]) throws {
            let children = try files.contentsOfDirectory(at: directory, includingPropertiesForKeys: keys)
                .sorted { $0.lastPathComponent < $1.lastPathComponent }
            for child in children {
                let name = child.lastPathComponent
                guard !name.hasPrefix("."), name != "__MACOSX" else { continue }
                let values = try child.resourceValues(forKeys: Set(keys))
                guard values.isSymbolicLink != true else { continue }
                if values.isDirectory == true {
                    try visit(child, prefix + [name])
                } else if let game = prefix.first {
                    let fileSize = values.fileSize ?? archiveFileSize(at: child, files: files) ?? 0
                    guard fileSize <= SaveZip.maxEntryDecompressedBytes,
                          fileSize <= SaveZip.maxTotalDecompressedBytes - totalBytes else {
                        throw SaveSync.Failure.archiveTooLarge
                    }
                    totalBytes += fileSize
                    let modified = values.contentModificationDate ?? Date()
                    entries.append(SaveZip.StreamEntry(
                        name: (prefix + [name]).joined(separator: "/"),
                        source: .file(child, expectedSize: fileSize),
                        modified: modified
                    ))
                    games.insert(game)
                }
            }
        }

        for location in locations {
            try visit(location.directory, [location.archiveKey])
            if games.contains(location.archiveKey) {
                locationMetadata[location.archiveKey] = AllSavesArchiveLocation(
                    syncName: location.syncName,
                    components: location.relativeComponents
                )
            }
        }
        guard !entries.isEmpty else { throw SaveSync.Failure.noSavesToExport }

        let needsLocationManifest = locationMetadata.contains { key, meta in
            meta.components != ["Saves", key] || meta.syncName != key
        }
        let manifestData = try JSONEncoder().encode(
            AllSavesArchiveManifest(
                version: needsLocationManifest ? 2 : 1,
                kind: "all-saves",
                locations: needsLocationManifest ? locationMetadata : nil
            )
        )
        guard manifestData.count <= SaveZip.maxEntryDecompressedBytes,
              manifestData.count <= SaveZip.maxTotalDecompressedBytes - totalBytes else {
            throw SaveSync.Failure.archiveTooLarge
        }
        var archiveEntries = [SaveZip.StreamEntry(name: allSavesManifestEntryName, source: .data(manifestData), modified: Date())]
        archiveEntries.append(contentsOf: entries)

        let formatter = DateFormatter()
        formatter.dateFormat = "yyyyMMdd-HHmmss"
        let zipURL = destination ?? files.temporaryDirectory.appendingPathComponent("AliceHub-Saves-\(formatter.string(from: Date())).zip")
        let stagingURL = destination == nil
            ? zipURL
            : zipURL.deletingLastPathComponent().appendingPathComponent(".\(zipURL.lastPathComponent).\(UUID().uuidString).tmp")
        do {
            try SaveZip.write(archiveEntries, to: stagingURL)
            guard let zipSize = archiveFileSize(at: stagingURL, files: files), zipSize <= maxArchiveBytes else {
                throw SaveSync.Failure.archiveTooLarge
            }
            if stagingURL != zipURL {
                try? files.removeItem(at: zipURL)
                try files.moveItem(at: stagingURL, to: zipURL)
            }
        } catch {
            try? files.removeItem(at: stagingURL)
            throw error
        }
        return ArchiveSummary(url: zipURL, fileCount: entries.count, gameCount: games.count)
    }

    /// Imports an all-games saves ZIP into Documents/Saves, backing up each existing game
    /// via SaveManager before overwriting any files.
    static func importAllSavesZip(
        from archiveURL: URL,
        documents: URL? = nil,
        support: URL? = nil,
        maxArchiveBytes: Int = SaveSyncFolder.maxAllSavesArchiveBytes
    ) throws -> ArchiveSummary {
        let access = archiveURL.startAccessingSecurityScopedResource()
        defer { if access { archiveURL.stopAccessingSecurityScopedResource() } }

        let files = FileManager.default
        let root = documents ?? MacPaths.root
        var coordError: NSError?
        var readResult: Result<[SaveZip.Entry], Error> = .failure(SaveZip.Failure.invalidArchive)
        NSFileCoordinator().coordinate(readingItemAt: archiveURL, options: [], error: &coordError) { coordinatedURL in
            readResult = Result {
                guard let fileSize = archiveFileSize(at: coordinatedURL, files: files) else {
                    throw SaveZip.Failure.invalidArchive
                }
                guard fileSize <= maxArchiveBytes else {
                    throw SaveSync.Failure.archiveTooLarge
                }
                return try SaveZip.read(coordinatedURL)
            }
        }
        if let coordError { throw coordError }
        let entries = try readResult.get()

        var manifestVersion: Int?
        var manifestLocations: [String: AllSavesArchiveLocation] = [:]
        var grouped: [String: [(parts: [String], entry: SaveZip.Entry)]] = [:]
        for entry in entries {
            guard !entry.name.hasSuffix("/") else { continue }
            if entry.name == allSavesManifestEntryName {
                if let manifest = try? JSONDecoder().decode(AllSavesArchiveManifest.self, from: entry.data),
                   (manifest.version == 1 || manifest.version == 2), manifest.kind == "all-saves" {
                    manifestVersion = manifest.version
                    manifestLocations = manifest.locations ?? [:]
                }
                continue
            }
            guard let parts = validateRelativeSegments(entry.name) else {
                // Ignore harmless metadata directories like __MACOSX or dotfiles; reject traversal.
                let normalized = entry.name.replacingOccurrences(of: "\\", with: "/")
                let rawParts = normalized.split(separator: "/").map(String.init)
                if rawParts.contains("..") || normalized.hasPrefix("/") {
                    throw SaveSync.Failure.unsafePath
                }
                continue
            }
            grouped[parts[0], default: []].append((Array(parts.dropFirst()), entry))
        }
        guard let manifestVersion else { throw SaveSync.Failure.notAllSavesBackup }
        guard !grouped.isEmpty else { throw SaveSync.Failure.invalidBackupArchive }

        try files.createDirectory(at: root, withIntermediateDirectories: true)
        let rootCanonical = root.resolvingSymlinksInPath().standardizedFileURL.pathComponents
        let caseSensitiveVolume = (try? root.resourceValues(forKeys: [.volumeSupportsCaseSensitiveNamesKey]).volumeSupportsCaseSensitiveNames) ?? false

        struct PlannedRestore {
            let archiveKey: String
            let targetComponents: [String]
            let syncName: String
        }
        var plan: [PlannedRestore] = []
        var seenDestinations: Set<String> = []
        for archiveKey in grouped.keys.sorted() {
            let targetComponents: [String]
            let syncName: String
            if manifestVersion == 2 {
                guard let meta = manifestLocations[archiveKey],
                      let validated = MacPaths.validateBackupRelativeComponents(meta.components),
                      !meta.syncName.isEmpty, meta.syncName != ".", meta.syncName != "..",
                      !meta.syncName.hasPrefix("."), meta.syncName != "__MACOSX",
                      !meta.syncName.contains("/"), !meta.syncName.contains("\\"), !meta.syncName.contains("\0") else {
                    throw SaveSync.Failure.unsafePath
                }
                targetComponents = validated
                syncName = meta.syncName
            } else {
                targetComponents = ["Saves", archiveKey]
                syncName = archiveKey
            }
            let rawDest = targetComponents.joined(separator: "/")
            let destKey = caseSensitiveVolume ? rawDest : rawDest.lowercased()
            guard seenDestinations.insert(destKey).inserted else {
                throw SaveSync.Failure.unsafePath
            }
            var seenFiles: Set<String> = []
            for item in grouped[archiveKey] ?? [] {
                let rawRel = item.parts.joined(separator: "/")
                let relKey = caseSensitiveVolume ? rawRel : rawRel.lowercased()
                guard seenFiles.insert(relKey).inserted else {
                    throw SaveSync.Failure.unsafePath
                }
            }
            plan.append(PlannedRestore(archiveKey: archiveKey, targetComponents: targetComponents, syncName: syncName))
        }

        var written = 0
        for entry in plan {
            var gameDir = root
            for component in entry.targetComponents {
                gameDir = gameDir.appendingPathComponent(component)
                if (try? files.destinationOfSymbolicLink(atPath: gameDir.path)) != nil {
                    throw SaveSync.Failure.unsafePath
                }
            }
            let gameParent = gameDir.deletingLastPathComponent()
            try files.createDirectory(at: gameParent, withIntermediateDirectories: true)
            let gameParentCanonical = gameParent.resolvingSymlinksInPath().standardizedFileURL.pathComponents
            guard gameParentCanonical.starts(with: rootCanonical) else { throw SaveSync.Failure.unsafePath }
            var isGameDir: ObjCBool = false
            if files.fileExists(atPath: gameDir.path, isDirectory: &isGameDir) {
                guard isGameDir.boolValue else { throw SaveSync.Failure.unsafePath }
                let manager = SaveManager(game: entry.syncName, directoryURL: gameDir, documents: root, support: support) { _, _ in }
                try manager.backup()
            } else {
                try files.createDirectory(at: gameDir, withIntermediateDirectories: true)
            }
            let baseCanonical = gameDir.resolvingSymlinksInPath().standardizedFileURL.pathComponents
            guard baseCanonical.starts(with: rootCanonical) else { throw SaveSync.Failure.unsafePath }
            var restoredPaths = Set<String>()
            for item in grouped[entry.archiveKey] ?? [] {
                var target = gameDir
                for part in item.parts {
                    target = target.appendingPathComponent(part)
                    if (try? files.destinationOfSymbolicLink(atPath: target.path)) != nil {
                        throw SaveSync.Failure.unsafePath
                    }
                }
                let parent = target.deletingLastPathComponent()
                try files.createDirectory(at: parent, withIntermediateDirectories: true)
                let parentCanonical = parent.resolvingSymlinksInPath().standardizedFileURL.pathComponents
                guard parentCanonical.starts(with: baseCanonical) else { throw SaveSync.Failure.unsafePath }
                try item.entry.data.write(to: target, options: .atomic)
                try? files.setAttributes([.modificationDate: item.entry.modified], ofItemAtPath: target.path)
                restoredPaths.insert(item.parts.joined(separator: "/"))
                written += 1
            }
            if !restoredPaths.isEmpty {
                SaveSyncFolder.clearConflictsAfterLocalReplace(game: entry.syncName, paths: restoredPaths, documents: root, support: support, localDirectory: gameDir)
            }
        }
        return ArchiveSummary(url: nil, fileCount: written, gameCount: grouped.count)
    }
}

// MARK: - Multi-Protocol Cloud Save Sync (WebDAV / SMB / SFTP / FTP(S) / NFS)

enum SyncProtocol: String, Codable, CaseIterable, Identifiable {
    case webdav
    case smb
    case sftp
    case ftp
    case nfs

    var id: String { rawValue }

    static let uiOrder: [SyncProtocol] = [.smb, .sftp, .webdav, .ftp, .nfs]

    var displayName: String {
        switch self {
        case .smb: return "SMB"
        case .sftp: return "SFTP"
        case .webdav: return "WebDAV"
        case .ftp: return "FTP"
        case .nfs: return "NFS"
        }
    }

    var defaultScheme: String {
        switch self {
        case .smb: return "smb"
        case .sftp: return "sftp"
        case .webdav: return "https"
        case .ftp: return "ftp"
        case .nfs: return "nfs"
        }
    }

    var urlPlaceholder: String {
        switch self {
        case .smb: return "smb://192.168.1.10/Share"
        case .sftp: return "sftp://192.168.1.10:22"
        case .webdav: return "https://example.com/dav/"
        case .ftp: return "ftp://192.168.1.10:21"
        case .nfs: return "nfs://192.168.1.10/export/saves"
        }
    }

    var supportsAuth: Bool { self != .nfs }
    var supportsSmbDomain: Bool { self == .smb }
    var supportsSshKey: Bool { self == .sftp }
    var supportsTlsInsecure: Bool { self == .ftp }

    func normalizeServerUrl(_ raw: String) -> String {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return "" }
        if self == .webdav {
            return WebDavClient.normalizeServerUrl(trimmed)
        }
        let withScheme = trimmed.contains("://") ? trimmed : "\(defaultScheme)://\(trimmed)"
        var out = withScheme
        while out.hasSuffix("/") && !out.hasSuffix("://") {
            out.removeLast()
        }
        return out
    }

    static func fromId(_ raw: String?) -> SyncProtocol {
        switch raw?.trimmingCharacters(in: .whitespacesAndNewlines).lowercased() ?? "" {
        case "smb", "smb2", "smb3": return .smb
        case "sftp", "ssh": return .sftp
        case "ftp", "ftps", "ftpes": return .ftp
        case "nfs", "nfs3", "nfs4": return .nfs
        default: return .webdav
        }
    }

    static func fromUrl(_ url: String?) -> SyncProtocol {
        let lower = url?.trimmingCharacters(in: .whitespacesAndNewlines).lowercased() ?? ""
        if lower.hasPrefix("smb://") { return .smb }
        if lower.hasPrefix("sftp://") { return .sftp }
        if lower.hasPrefix("ftp://") || lower.hasPrefix("ftps://") || lower.hasPrefix("ftpes://") { return .ftp }
        if lower.hasPrefix("nfs://") { return .nfs }
        return .webdav
    }
}

struct WebDavConfig: Codable, Equatable {
    static let defaultRemotePath = "/AliceHub/Saves"

    var enabled: Bool = false
    var autoSync: Bool = true
    var serverUrl: String = ""
    var username: String = ""
    var password: String = ""
    var remotePath: String = WebDavConfig.defaultRemotePath
    var lastSyncTime: TimeInterval = 0
    var syncAllGames: Bool = true
    var selectedGames: [String] = []
    var syncProtocol: SyncProtocol = .webdav
    var smbDomain: String = ""
    var sshPrivateKey: String = ""
    var tlsInsecure: Bool = false

    var isConfigured: Bool {
        !serverUrl.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    var isActive: Bool {
        enabled && isConfigured
    }

    var isAutoSyncActive: Bool {
        isActive && autoSync
    }

    func shouldSync(game: String) -> Bool {
        syncAllGames || selectedGames.contains(game)
    }

    func normalizedServerUrl() -> String {
        syncProtocol.normalizeServerUrl(serverUrl)
    }

    func normalizedRemotePath() -> String {
        let trimmed = remotePath.trimmingCharacters(in: .whitespacesAndNewlines)
        return WebDavClient.normalizeRemotePath(trimmed.isEmpty ? Self.defaultRemotePath : trimmed)
    }

    func serverFingerprint() -> String {
        let user = username.trimmingCharacters(in: .whitespacesAndNewlines)
        let key: String
        if syncProtocol == .webdav {
            key = "\(normalizedServerUrl())|\(user)|\(normalizedRemotePath())"
        } else {
            let domain = smbDomain.trimmingCharacters(in: .whitespacesAndNewlines)
            key = "\(syncProtocol.rawValue)|\(normalizedServerUrl())|\(user)|\(domain)|\(normalizedRemotePath())"
        }
        let digest = SHA256.hash(data: Data(key.utf8)).map { String(format: "%02x", $0) }.joined()
        return String(digest.prefix(16))
    }
}

protocol RemoteSaveTransport: AnyObject {
    func testConnection(remoteRoot: String) throws
    func ensureDirectory(_ relativeDirPath: String, isCancelled: () -> Bool) throws
    func listDirectory(_ relativeDirPath: String, parentRelPath: String, isCancelled: () -> Bool) throws -> [WebDavEntry]?
    func download(_ relativeFilePath: String, expected: WebDavEntry, isCancelled: () -> Bool) throws -> Data
    func upload(_ relativeFilePath: String, data: Data, expectedEtag: String?, createOnly: Bool,
                isCancelled: () -> Bool) throws -> (etag: String?, lastModified: String?)
}

extension RemoteSaveTransport {
    func ensureDirectory(_ relativeDirPath: String) throws {
        try ensureDirectory(relativeDirPath, isCancelled: { false })
    }

    func listDirectory(_ relativeDirPath: String, isCancelled: () -> Bool = { false }) throws -> [WebDavEntry]? {
        try listDirectory(relativeDirPath, parentRelPath: "", isCancelled: isCancelled)
    }

    func listDirectory(_ relativeDirPath: String, parentRelPath: String) throws -> [WebDavEntry]? {
        try listDirectory(relativeDirPath, parentRelPath: parentRelPath, isCancelled: { false })
    }
}

struct WebDavEntry: Equatable {
    let name: String
    let relativePath: String
    let isDirectory: Bool
    let size: Int64
    let etag: String?
    let lastModified: String?
}

enum WebDavError: LocalizedError {
    case invalidURL
    case authenticationFailed(Int)
    case httpStatus(Int, String)
    case network(String)
    case cancelled

    var errorDescription: String? {
        switch self {
        case .invalidURL:
            return hubText("WebDAV 服务器地址无效。")
        case .authenticationFailed(let code):
            return hubText("WebDAV 认证失败（HTTP %lld），请检查用户名和密码。", code)
        case .httpStatus(let code, let op):
            return hubText("WebDAV 请求失败（%@：HTTP %lld）。", op, code)
        case .network(let detail):
            return detail
        case .cancelled:
            return hubText("同步已取消。")
        }
    }
}

final class WebDavClient: RemoteSaveTransport {
    private static let propfindBody = Data(
        ("<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            + "<D:propfind xmlns:D=\"DAV:\">"
            + "<D:prop><D:resourcetype/><D:getcontentlength/><D:getetag/><D:getlastmodified/></D:prop>"
            + "</D:propfind>").utf8
    )

    private static let segmentAllowed: CharacterSet = {
        var set = CharacterSet()
        set.insert(charactersIn: "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~")
        return set
    }()

    static func normalizeServerUrl(_ raw: String) -> String {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return "" }
        let withScheme = trimmed.contains("://") ? trimmed : "https://\(trimmed)"
        return withScheme.hasSuffix("/") ? String(withScheme.dropLast()) : withScheme
    }

    static func normalizeRemotePath(_ raw: String) -> String {
        let parts = raw.replacingOccurrences(of: "\\", with: "/")
            .split(separator: "/")
            .map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
            .filter { !$0.isEmpty && $0 != "." && $0 != ".." }
        return parts.isEmpty ? "" : "/" + parts.joined(separator: "/")
    }

    static func encodeSegment(_ segment: String) -> String {
        segment.addingPercentEncoding(withAllowedCharacters: segmentAllowed) ?? segment
    }

    static func decodeHrefPath(_ rawHref: String) -> String {
        let rawPath: String
        if rawHref.lowercased().hasPrefix("http://") || rawHref.lowercased().hasPrefix("https://"),
           let components = URLComponents(string: rawHref) {
            rawPath = components.percentEncodedPath
        } else {
            let noQuery = rawHref.split(separator: "?", maxSplits: 1).first.map(String.init) ?? rawHref
            rawPath = noQuery.split(separator: "#", maxSplits: 1).first.map(String.init) ?? noQuery
        }
        let decoded = rawPath.removingPercentEncoding ?? rawPath
        let parts = decoded.split(separator: "/").map(String.init)
        return parts.isEmpty ? "/" : "/" + parts.joined(separator: "/")
    }

    private final class PropfindParser: NSObject, XMLParserDelegate {
        private let requestedDecodedPath: String
        private let requestedParts: [String]
        private let parentRelPath: String

        var entries: [WebDavEntry] = []
        var responseCount = 0
        var matchedCollection = false
        private var seen: Set<String> = []

        private var inResponse = false
        private var inPropstat = false
        private var inProp = false
        private var inResourcetype = false
        private var currentText = ""

        private var href = ""
        private var propstatStatus = ""
        private var propstatIsDir = false
        private var propstatSize: Int64 = -1
        private var propstatEtag: String?
        private var propstatLastMod: String?

        private var chosenOk = false
        private var chosenIsDir = false
        private var chosenSize: Int64 = -1
        private var chosenEtag: String?
        private var chosenLastMod: String?
        private var hasPropstat = false

        init(requestedPath: String, parentRelPath: String) {
            self.requestedDecodedPath = WebDavClient.decodeHrefPath(requestedPath)
            self.requestedParts = self.requestedDecodedPath.split(separator: "/").map(String.init)
            self.parentRelPath = parentRelPath
        }

        private func localName(_ qName: String) -> String {
            (qName.split(separator: ":").last.map(String.init) ?? qName).lowercased()
        }

        func parser(_ parser: XMLParser, didStartElement elementName: String, namespaceURI: String?,
                    qualifiedName qName: String?, attributes attributeDict: [String: String] = [:]) {
            let name = localName(elementName)
            currentText = ""
            switch name {
            case "response":
                inResponse = true
                href = ""
                chosenOk = false
                chosenIsDir = false
                chosenSize = -1
                chosenEtag = nil
                chosenLastMod = nil
                hasPropstat = false
            case "propstat" where inResponse:
                inPropstat = true
                propstatStatus = ""
                propstatIsDir = false
                propstatSize = -1
                propstatEtag = nil
                propstatLastMod = nil
            case "prop" where inPropstat:
                inProp = true
            case "resourcetype" where inProp:
                inResourcetype = true
            case "collection" where inResourcetype:
                propstatIsDir = true
            default:
                break
            }
        }

        func parser(_ parser: XMLParser, foundCharacters string: String) {
            currentText += string
        }

        func parser(_ parser: XMLParser, didEndElement elementName: String, namespaceURI: String?, qualifiedName qName: String?) {
            let name = localName(elementName)
            let trimmed = currentText.trimmingCharacters(in: .whitespacesAndNewlines)
            if inResponse && !inPropstat && name == "href" {
                href = trimmed
            } else if inPropstat && !inProp && name == "status" {
                propstatStatus = trimmed
            } else if inProp {
                switch name {
                case "getcontentlength":
                    if let parsed = Int64(trimmed) { propstatSize = parsed }
                case "getetag":
                    if !trimmed.isEmpty { propstatEtag = trimmed }
                case "getlastmodified":
                    if !trimmed.isEmpty { propstatLastMod = trimmed }
                case "resourcetype":
                    inResourcetype = false
                case "prop":
                    inProp = false
                default:
                    break
                }
            }
            if name == "propstat" && inPropstat {
                let is200 = propstatStatus.contains(" 200 ") || propstatStatus.hasSuffix(" 200") || propstatStatus.isEmpty
                if !hasPropstat || (is200 && !chosenOk) {
                    hasPropstat = true
                    chosenOk = is200
                    chosenIsDir = propstatIsDir
                    chosenSize = propstatSize
                    chosenEtag = propstatEtag
                    chosenLastMod = propstatLastMod
                }
                inPropstat = false
            } else if name == "response" && inResponse {
                commitResponse()
                inResponse = false
            }
            currentText = ""
        }

        private func commitResponse() {
            guard !href.isEmpty, hasPropstat else { return }
            responseCount += 1
            let decoded = WebDavClient.decodeHrefPath(href)
            if decoded == requestedDecodedPath {
                matchedCollection = true
                return
            }
            let parts = decoded.split(separator: "/").map(String.init)
            guard parts.count == requestedParts.count + 1 else { return }
            for i in requestedParts.indices {
                if parts[i] != requestedParts[i] { return }
            }
            matchedCollection = true
            let name = parts[parts.count - 1]
            guard !name.isEmpty, name != ".", name != ".." else { return }
            let rel = parentRelPath.isEmpty ? name : "\(parentRelPath)/\(name)"
            guard seen.insert(rel).inserted else { return }
            let isDir = chosenIsDir || href.hasSuffix("/")
            entries.append(WebDavEntry(
                name: name,
                relativePath: rel,
                isDirectory: isDir,
                size: chosenSize,
                etag: chosenEtag,
                lastModified: chosenLastMod
            ))
        }
    }

    static func isStrongEtag(_ raw: String?) -> Bool {
        guard let trimmed = raw?.trimmingCharacters(in: .whitespacesAndNewlines),
              trimmed.count >= 2,
              !trimmed.lowercased().hasPrefix("w/") else { return false }
        return trimmed.hasPrefix("\"") && trimmed.hasSuffix("\"")
    }

    static func parsePropfindXml(_ data: Data, requestedPath: String, parentRelPath: String) -> [WebDavEntry] {
        parsePropfindResult(data, requestedPath: requestedPath, parentRelPath: parentRelPath).entries
    }

    private static func parsePropfindResult(_ data: Data, requestedPath: String, parentRelPath: String) -> (entries: [WebDavEntry], matchedCollection: Bool) {
        let delegate = PropfindParser(requestedPath: requestedPath, parentRelPath: parentRelPath)
        let parser = XMLParser(data: data)
        parser.shouldResolveExternalEntities = false
        parser.delegate = delegate
        _ = parser.parse()
        let matched = delegate.responseCount == 0 || delegate.matchedCollection
        return (delegate.entries, matched)
    }

    private final class SessionDelegate: NSObject, URLSessionTaskDelegate {
        let username: String
        let password: String
        let originScheme: String
        let originHost: String
        let originPort: Int

        init(username: String, password: String, baseURL: URL) {
            self.username = username
            self.password = password
            self.originScheme = (baseURL.scheme ?? "https").lowercased()
            self.originHost = (baseURL.host ?? "").lowercased()
            self.originPort = baseURL.port ?? (self.originScheme == "https" ? 443 : 80)
        }

        func urlSession(_ session: URLSession, task: URLSessionTask,
                        didReceive challenge: URLAuthenticationChallenge,
                        completionHandler: @escaping (URLSession.AuthChallengeDisposition, URLCredential?) -> Void) {
            let method = challenge.protectionSpace.authenticationMethod
            if (method == NSURLAuthenticationMethodHTTPBasic || method == NSURLAuthenticationMethodHTTPDigest),
               challenge.previousFailureCount == 0,
               (!username.isEmpty || !password.isEmpty) {
                completionHandler(.useCredential, URLCredential(user: username, password: password, persistence: .forSession))
                return
            }
            completionHandler(.performDefaultHandling, nil)
        }

        func urlSession(_ session: URLSession, task: URLSessionTask,
                        willPerformHTTPRedirection response: HTTPURLResponse,
                        newRequest request: URLRequest,
                        completionHandler: @escaping (URLRequest?) -> Void) {
            guard let url = request.url,
                  let scheme = url.scheme?.lowercased(),
                  let host = url.host?.lowercased() else {
                completionHandler(nil)
                return
            }
            let port = url.port ?? (scheme == "https" ? 443 : 80)
            if scheme == originScheme && host == originHost && port == originPort {
                completionHandler(request)
            } else {
                completionHandler(nil)
            }
        }
    }

    private let baseURL: URL
    private let basePathSegments: [String]
    private let username: String
    private let password: String
    private let session: URLSession

    init(config: WebDavConfig, timeout: TimeInterval = 12) throws {
        let normalized = config.normalizedServerUrl()
        guard let url = URL(string: normalized),
              let scheme = url.scheme?.lowercased(),
              (scheme == "http" || scheme == "https"),
              let host = url.host, !host.isEmpty else {
            throw WebDavError.invalidURL
        }
        self.baseURL = url
        self.username = config.username.trimmingCharacters(in: .whitespacesAndNewlines)
        self.password = config.password
        let decodedBase = Self.decodeHrefPath(url.path)
        self.basePathSegments = decodedBase.split(separator: "/").map(String.init)

        let sessionConfig = URLSessionConfiguration.ephemeral
        sessionConfig.timeoutIntervalForRequest = timeout
        sessionConfig.timeoutIntervalForResource = max(timeout * 2, 30)
        sessionConfig.requestCachePolicy = .reloadIgnoringLocalCacheData
        sessionConfig.urlCache = nil
        sessionConfig.httpCookieStorage = nil
        let delegate = SessionDelegate(username: self.username, password: self.password, baseURL: url)
        self.session = URLSession(configuration: sessionConfig, delegate: delegate, delegateQueue: nil)
    }

    deinit {
        session.finishTasksAndInvalidate()
    }

    private func buildURL(relativePath: String, trailingSlash: Bool) throws -> (url: URL, encodedPath: String) {
        let relSegments = relativePath.replacingOccurrences(of: "\\", with: "/")
            .split(separator: "/")
            .map(String.init)
            .filter { !$0.isEmpty && $0 != "." && $0 != ".." }
        let all = basePathSegments + relSegments
        let joined = all.isEmpty ? "/" : "/" + all.map(Self.encodeSegment).joined(separator: "/")
        let encodedPath = (trailingSlash && !joined.hasSuffix("/")) ? joined + "/" : joined
        var comps = URLComponents()
        comps.scheme = baseURL.scheme
        comps.host = baseURL.host
        comps.port = baseURL.port
        comps.percentEncodedPath = encodedPath
        guard let url = comps.url else { throw WebDavError.invalidURL }
        return (url, encodedPath)
    }

    private final class DataTaskResult: @unchecked Sendable {
        private let lock = NSLock()
        private var data: Data?
        private var response: URLResponse?
        private var error: Error?

        func set(data: Data?, response: URLResponse?, error: Error?) {
            lock.lock()
            self.data = data
            self.response = response
            self.error = error
            lock.unlock()
        }

        func get() -> (data: Data?, response: URLResponse?, error: Error?) {
            lock.lock()
            defer { lock.unlock() }
            return (data, response, error)
        }
    }

    private func performOnce(method: String, url: URL, encodedPath: String,
                             headers: [String: String], body: Data?,
                             sendPreemptiveBasic: Bool,
                             isCancelled: () -> Bool) throws -> (status: Int, headers: [String: String], body: Data, encodedPath: String) {
        if isCancelled() { throw WebDavError.cancelled }
        var request = URLRequest(url: url)
        request.httpMethod = method
        request.setValue("AliceHub-WebDAV/1.0", forHTTPHeaderField: "User-Agent")
        if sendPreemptiveBasic && (!username.isEmpty || !password.isEmpty) {
            let token = Data("\(username):\(password)".utf8).base64EncodedString()
            request.setValue("Basic \(token)", forHTTPHeaderField: "Authorization")
        }
        for (k, v) in headers {
            request.setValue(v, forHTTPHeaderField: k)
        }
        request.httpBody = body

        let semaphore = DispatchSemaphore(value: 0)
        let box = DataTaskResult()
        let task = session.dataTask(with: request) { data, response, error in
            box.set(data: data, response: response, error: error)
            semaphore.signal()
        }
        task.resume()
        while semaphore.wait(timeout: .now() + 0.15) == .timedOut {
            if isCancelled() {
                task.cancel()
                throw WebDavError.cancelled
            }
        }
        let outcome = box.get()
        if let outError = outcome.error {
            throw WebDavError.network(outError.localizedDescription)
        }
        guard let http = outcome.response as? HTTPURLResponse else {
            throw WebDavError.network(hubText("服务器响应异常。"))
        }
        var lowerHeaders: [String: String] = [:]
        for (k, v) in http.allHeaderFields {
            lowerHeaders["\(k)".lowercased()] = "\(v)"
        }
        let effectivePath: String
        if let finalURL = http.url,
           let comps = URLComponents(url: finalURL, resolvingAgainstBaseURL: true),
           !comps.percentEncodedPath.isEmpty {
            effectivePath = comps.percentEncodedPath
        } else {
            effectivePath = encodedPath
        }
        return (http.statusCode, lowerHeaders, outcome.data ?? Data(), effectivePath)
    }

    private func perform(method: String, relativePath: String, trailingSlash: Bool,
                         headers: [String: String] = [:], body: Data? = nil,
                         isCancelled: () -> Bool = { false }) throws -> (status: Int, headers: [String: String], body: Data, encodedPath: String) {
        if isCancelled() { throw WebDavError.cancelled }
        let (url, encodedPath) = try buildURL(relativePath: relativePath, trailingSlash: trailingSlash)
        let first = try performOnce(
            method: method, url: url, encodedPath: encodedPath,
            headers: headers, body: body, sendPreemptiveBasic: true, isCancelled: isCancelled
        )
        if first.status == 401,
           (!username.isEmpty || !password.isEmpty),
           let authChallenge = first.headers["www-authenticate"]?.lowercased(),
           authChallenge.contains("digest") {
            return try performOnce(
                method: method, url: url, encodedPath: encodedPath,
                headers: headers, body: body, sendPreemptiveBasic: false, isCancelled: isCancelled
            )
        }
        return first
    }

    func testConnection(remoteRoot: String) throws {
        let resp = try perform(
            method: "PROPFIND",
            relativePath: "",
            trailingSlash: true,
            headers: ["Depth": "0", "Content-Type": "application/xml; charset=utf-8"],
            body: Self.propfindBody
        )
        if resp.status == 401 || resp.status == 403 {
            throw WebDavError.authenticationFailed(resp.status)
        }
        if !(200...299).contains(resp.status) && resp.status != 207 {
            let opt = try perform(method: "OPTIONS", relativePath: "", trailingSlash: true)
            if opt.status == 401 || opt.status == 403 {
                throw WebDavError.authenticationFailed(opt.status)
            }
            if !(200...299).contains(opt.status) {
                throw WebDavError.httpStatus(resp.status, "PROPFIND")
            }
        }
        let clean = Self.normalizeRemotePath(remoteRoot)
        if !clean.isEmpty {
            try ensureDirectory(clean)
        }
    }

    func ensureDirectory(_ relativeDirPath: String, isCancelled: () -> Bool = { false }) throws {
        let segments = relativeDirPath.replacingOccurrences(of: "\\", with: "/")
            .split(separator: "/")
            .map(String.init)
            .filter { !$0.isEmpty && $0 != "." && $0 != ".." }
        guard !segments.isEmpty else { return }
        var built = ""
        for seg in segments {
            built = built.isEmpty ? seg : "\(built)/\(seg)"
            let resp = try perform(method: "MKCOL", relativePath: built, trailingSlash: true, isCancelled: isCancelled)
            if [200, 201, 204, 301, 405].contains(resp.status) { continue }
            if resp.status == 401 || resp.status == 403 {
                throw WebDavError.authenticationFailed(resp.status)
            }
            let probe = try perform(
                method: "PROPFIND",
                relativePath: built,
                trailingSlash: true,
                headers: ["Depth": "0", "Content-Type": "application/xml; charset=utf-8"],
                body: Self.propfindBody,
                isCancelled: isCancelled
            )
            if probe.status == 207 || (200...299).contains(probe.status) { continue }
            throw WebDavError.httpStatus(resp.status, "MKCOL")
        }
    }

    func listDirectory(_ relativeDirPath: String, parentRelPath: String = "",
                       isCancelled: () -> Bool = { false }) throws -> [WebDavEntry]? {
        let resp = try perform(
            method: "PROPFIND",
            relativePath: relativeDirPath,
            trailingSlash: true,
            headers: ["Depth": "1", "Content-Type": "application/xml; charset=utf-8"],
            body: Self.propfindBody,
            isCancelled: isCancelled
        )
        if resp.status == 404 { return nil }
        if resp.status == 401 || resp.status == 403 {
            throw WebDavError.authenticationFailed(resp.status)
        }
        if resp.status != 207 && !(200...299).contains(resp.status) {
            throw WebDavError.httpStatus(resp.status, "PROPFIND")
        }
        let parsed = Self.parsePropfindResult(resp.body, requestedPath: resp.encodedPath, parentRelPath: parentRelPath)
        guard parsed.matchedCollection else {
            throw WebDavError.network(hubText("服务器返回的目录路径与请求不匹配。"))
        }
        return parsed.entries
    }

    func download(_ relativeFilePath: String, expected: WebDavEntry, isCancelled: () -> Bool = { false }) throws -> Data {
        let resp = try perform(method: "GET", relativePath: relativeFilePath, trailingSlash: false, isCancelled: isCancelled)
        if resp.status == 401 || resp.status == 403 {
            throw WebDavError.authenticationFailed(resp.status)
        }
        // No byte range was requested. Never commit a partial body under the listing's ETag.
        guard resp.status == 200 else {
            throw WebDavError.httpStatus(resp.status, "GET")
        }
        let etag = resp.headers["etag"]?.trimmingCharacters(in: .whitespacesAndNewlines)
        guard resp.headers["content-range"] == nil,
              expected.size < 0 || expected.size == Int64(resp.body.count),
              !Self.isStrongEtag(expected.etag) || !Self.isStrongEtag(etag) || expected.etag == etag else {
            throw WebDavError.network(hubText("服务器响应异常。"))
        }
        return resp.body
    }

    func upload(_ relativeFilePath: String, data: Data,
                expectedEtag: String? = nil,
                createOnly: Bool = false,
                isCancelled: () -> Bool = { false }) throws -> (etag: String?, lastModified: String?) {
        var headers = ["Content-Type": "application/octet-stream"]
        if createOnly {
            headers["If-None-Match"] = "*"
        } else if Self.isStrongEtag(expectedEtag), let etag = expectedEtag?.trimmingCharacters(in: .whitespacesAndNewlines) {
            headers["If-Match"] = etag
        }
        let resp = try perform(
            method: "PUT",
            relativePath: relativeFilePath,
            trailingSlash: false,
            headers: headers,
            body: data,
            isCancelled: isCancelled
        )
        if resp.status == 401 || resp.status == 403 {
            throw WebDavError.authenticationFailed(resp.status)
        }
        guard (200...299).contains(resp.status) else {
            throw WebDavError.httpStatus(resp.status, "PUT")
        }
        let etag = resp.headers["etag"]?.trimmingCharacters(in: .whitespacesAndNewlines)
        let lastMod = resp.headers["last-modified"]?.trimmingCharacters(in: .whitespacesAndNewlines)
        return (etag?.isEmpty == false ? etag : nil, lastMod?.isEmpty == false ? lastMod : nil)
    }
}

final class NativeSyncTransport: RemoteSaveTransport {
    private static let maxFileBytes = 64 * 1024 * 1024
    private let config: WebDavConfig
    private let timeoutMs: Int32
#if ALICEHUB_HAS_SYNC_TRANSPORT
    private var session: OpaquePointer?

    private final class CancelBox {
        let fn: () -> Bool
        init(_ fn: @escaping () -> Bool) { self.fn = fn }
    }

    private static let cancelTrampoline: AliceSyncCancelFn = { ctx in
        guard let ctx else { return false }
        return Unmanaged<CancelBox>.fromOpaque(ctx).takeUnretainedValue().fn()
    }

    private static func withCancelContext<T>(_ isCancelled: () -> Bool, _ body: (UnsafeMutableRawPointer) throws -> T) rethrows -> T {
        try withoutActuallyEscaping(isCancelled) { escapable in
            let box = CancelBox(escapable)
            return try body(Unmanaged.passUnretained(box).toOpaque())
        }
    }

    private static func readCString<T>(_ value: T) -> String {
        withUnsafeBytes(of: value) { raw in
            guard let ptr = raw.baseAddress?.assumingMemoryBound(to: UInt8.self) else { return "" }
            var len = 0
            while len < raw.count && ptr[len] != 0 { len += 1 }
            return String(decoding: UnsafeBufferPointer(start: ptr, count: len), as: UTF8.self)
        }
    }

    private static func cProtocol(_ proto: SyncProtocol) -> AliceSyncProtocol {
        switch proto {
        case .webdav: return ALICE_SYNC_PROTO_WEBDAV
        case .smb: return ALICE_SYNC_PROTO_SMB
        case .sftp: return ALICE_SYNC_PROTO_SFTP
        case .ftp: return ALICE_SYNC_PROTO_FTP
        case .nfs: return ALICE_SYNC_PROTO_NFS
        }
    }

    private func buildEndpoint(remoteRootOverride: String? = nil) -> AliceSyncEndpoint {
        var ep = AliceSyncEndpoint()
        let url = config.normalizedServerUrl()
        let user = config.username.trimmingCharacters(in: .whitespacesAndNewlines)
        let remotePath = remoteRootOverride.map { WebDavClient.normalizeRemotePath($0) } ?? config.normalizedRemotePath()
        let domain = config.smbDomain.trimmingCharacters(in: .whitespacesAndNewlines)
        url.withCString { cUrl in
            user.withCString { cUser in
                config.password.withCString { cPass in
                    remotePath.withCString { cRemote in
                        domain.withCString { cDomain in
                            config.sshPrivateKey.withCString { cKey in
                                alice_sync_endpoint_init(
                                    &ep,
                                    Self.cProtocol(config.syncProtocol),
                                    cUrl,
                                    cUser,
                                    cPass,
                                    cRemote,
                                    cDomain,
                                    cKey,
                                    config.tlsInsecure,
                                    timeoutMs
                                )
                            }
                        }
                    }
                }
            }
        }
        return ep
    }

    private static func mapError(_ rc: AliceSyncResult, errBuf: [CChar], op: String) -> Error {
        let msg = String(cString: errBuf).trimmingCharacters(in: .whitespacesAndNewlines)
        switch rc {
        case ALICE_SYNC_ERR_AUTH:
            return WebDavError.authenticationFailed(401)
        case ALICE_SYNC_ERR_CONFLICT:
            return WebDavError.httpStatus(412, op)
        case ALICE_SYNC_ERR_CANCELLED:
            return WebDavError.cancelled
        case ALICE_SYNC_ERR_INVALID:
            return msg.isEmpty ? WebDavError.invalidURL : WebDavError.network(msg)
        default:
            return WebDavError.network(msg.isEmpty ? hubText("服务器响应异常。") : msg)
        }
    }

    private func requireSession(isCancelled: () -> Bool) throws -> OpaquePointer {
        if isCancelled() { throw WebDavError.cancelled }
        if let session { return session }
        var ep = buildEndpoint()
        var err = [CChar](repeating: 0, count: Int(ALICE_SYNC_ERR_SIZE))
        let opened = Self.withCancelContext(isCancelled) { ctx in
            alice_sync_session_open(&ep, Self.cancelTrampoline, ctx, &err, err.count)
        }
        guard let opened else {
            let msg = String(cString: err).trimmingCharacters(in: .whitespacesAndNewlines)
            if msg.lowercased().contains("auth") || msg.contains("530") || msg.lowercased().contains("password") {
                throw WebDavError.authenticationFailed(401)
            }
            throw WebDavError.network(msg.isEmpty ? hubText("服务器响应异常。") : msg)
        }
        session = opened
        return opened
    }
#endif

    init(config: WebDavConfig, timeout: TimeInterval = 15) throws {
        guard config.isConfigured else { throw WebDavError.invalidURL }
        self.config = config
        self.timeoutMs = Int32(max(3000, Int(timeout * 1000)))
    }

    deinit {
#if ALICEHUB_HAS_SYNC_TRANSPORT
        if let session {
            alice_sync_session_close(session)
        }
#endif
    }

    func testConnection(remoteRoot: String) throws {
#if ALICEHUB_HAS_SYNC_TRANSPORT
        var ep = buildEndpoint(remoteRootOverride: remoteRoot.isEmpty ? nil : remoteRoot)
        var err = [CChar](repeating: 0, count: Int(ALICE_SYNC_ERR_SIZE))
        let rc = alice_sync_test(&ep, nil, nil, &err, err.count)
        if rc != ALICE_SYNC_OK {
            throw Self.mapError(rc, errBuf: err, op: "TEST")
        }
#else
        throw WebDavError.network("Native sync transport unavailable in standalone test build")
#endif
    }

    func ensureDirectory(_ relativeDirPath: String, isCancelled: () -> Bool) throws {
#if ALICEHUB_HAS_SYNC_TRANSPORT
        let sess = try requireSession(isCancelled: isCancelled)
        let clean = relativeDirPath.trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        var err = [CChar](repeating: 0, count: Int(ALICE_SYNC_ERR_SIZE))
        let rc = Self.withCancelContext(isCancelled) { ctx in
            clean.withCString { cdir in
                alice_sync_ensure_dir(sess, cdir, Self.cancelTrampoline, ctx, &err, err.count)
            }
        }
        if rc != ALICE_SYNC_OK {
            throw Self.mapError(rc, errBuf: err, op: "MKCOL")
        }
#else
        throw WebDavError.network("Native sync transport unavailable in standalone test build")
#endif
    }

    func listDirectory(_ relativeDirPath: String, parentRelPath: String, isCancelled: () -> Bool) throws -> [WebDavEntry]? {
#if ALICEHUB_HAS_SYNC_TRANSPORT
        let sess = try requireSession(isCancelled: isCancelled)
        let cleanDir = relativeDirPath.trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        let cleanParent = parentRelPath.trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        var list = AliceSyncEntryList()
        defer { alice_sync_entry_list_free(&list) }
        var err = [CChar](repeating: 0, count: Int(ALICE_SYNC_ERR_SIZE))
        let rc = Self.withCancelContext(isCancelled) { ctx in
            cleanDir.withCString { cdir in
                cleanParent.withCString { cparent in
                    alice_sync_list_dir(sess, cdir, cparent, &list, Self.cancelTrampoline, ctx, &err, err.count)
                }
            }
        }
        if rc == ALICE_SYNC_ERR_NOT_FOUND { return nil }
        if rc != ALICE_SYNC_OK {
            throw Self.mapError(rc, errBuf: err, op: "LIST")
        }
        var out: [WebDavEntry] = []
        out.reserveCapacity(list.count)
        if let items = list.items {
            for idx in 0..<list.count {
                let item = items[idx]
                let name = Self.readCString(item.name)
                let rel = Self.readCString(item.rel_path)
                let meta = Self.readCString(item.meta_tag)
                let mtime = item.mtime_sec > 0 ? String(item.mtime_sec) : nil
                out.append(WebDavEntry(
                    name: name,
                    relativePath: rel,
                    isDirectory: item.is_dir,
                    size: item.size,
                    etag: meta.isEmpty ? nil : meta,
                    lastModified: mtime
                ))
            }
        }
        return out
#else
        throw WebDavError.network("Native sync transport unavailable in standalone test build")
#endif
    }

    func download(_ relativeFilePath: String, expected: WebDavEntry, isCancelled: () -> Bool) throws -> Data {
#if ALICEHUB_HAS_SYNC_TRANSPORT
        let sess = try requireSession(isCancelled: isCancelled)
        let clean = relativeFilePath.trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        var outPtr: UnsafeMutablePointer<UInt8>? = nil
        var outLen: Int = 0
        defer { if let outPtr { alice_sync_free(outPtr) } }
        var err = [CChar](repeating: 0, count: Int(ALICE_SYNC_ERR_SIZE))
        let rc = Self.withCancelContext(isCancelled) { ctx in
            clean.withCString { cpath in
                alice_sync_download(
                    sess,
                    cpath,
                    Self.maxFileBytes,
                    &outPtr,
                    &outLen,
                    Self.cancelTrampoline,
                    ctx,
                    &err,
                    err.count
                )
            }
        }
        if rc != ALICE_SYNC_OK {
            throw Self.mapError(rc, errBuf: err, op: "GET")
        }
        let data = outPtr.map { Data(bytes: $0, count: outLen) } ?? Data()
        if expected.size >= 0 && Int64(data.count) != expected.size {
            throw WebDavError.network(hubText("服务器响应异常。"))
        }
        return data
#else
        throw WebDavError.network("Native sync transport unavailable in standalone test build")
#endif
    }

    func upload(_ relativeFilePath: String, data: Data, expectedEtag: String?, createOnly: Bool,
                isCancelled: () -> Bool) throws -> (etag: String?, lastModified: String?) {
#if ALICEHUB_HAS_SYNC_TRANSPORT
        let sess = try requireSession(isCancelled: isCancelled)
        let clean = relativeFilePath.trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        var entry = AliceSyncEntry()
        var err = [CChar](repeating: 0, count: Int(ALICE_SYNC_ERR_SIZE))
        let expectedTag = expectedEtag?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        let rc: AliceSyncResult = Self.withCancelContext(isCancelled) { ctx in
            clean.withCString { cpath in
                expectedTag.withCString { cexpected in
                    let expPtr: UnsafePointer<CChar>? = expectedTag.isEmpty ? nil : cexpected
                    if data.isEmpty {
                        return alice_sync_upload(
                            sess, cpath, nil, 0, expPtr, createOnly, &entry,
                            Self.cancelTrampoline, ctx, &err, err.count
                        )
                    }
                    return data.withUnsafeBytes { raw in
                        let ptr = raw.bindMemory(to: UInt8.self).baseAddress
                        return alice_sync_upload(
                            sess, cpath, ptr, data.count, expPtr, createOnly, &entry,
                            Self.cancelTrampoline, ctx, &err, err.count
                        )
                    }
                }
            }
        }
        if rc != ALICE_SYNC_OK {
            throw Self.mapError(rc, errBuf: err, op: "PUT")
        }
        let meta = Self.readCString(entry.meta_tag)
        let mtime = entry.mtime_sec > 0 ? String(entry.mtime_sec) : nil
        return (meta.isEmpty ? nil : meta, mtime)
#else
        throw WebDavError.network("Native sync transport unavailable in standalone test build")
#endif
    }
}

enum WebDavSaveSync {
    private static let configFileName = "webdav_sync.json"
    private static let keychainService = "io.github.alicehub.webdav"
    private static let keychainAccount = "default"
    private static let keychainSshKeyAccount = "ssh_private_key"
    private static let maxScanDepth = 16
    private static let diagnosticLogs: Set<String> = ["crash.log", "crash_history.log", "last_error.log"]

    private struct StoredConfig: Codable {
        var enabled: Bool
        var autoSync: Bool
        var serverUrl: String
        var username: String
        var passwordFallback: String?
        var remotePath: String
        var lastSyncTime: TimeInterval
        var syncAllGames: Bool?
        var selectedGames: [String]?
        var syncProtocol: String?
        var smbDomain: String?
        var sshPrivateKeyFallback: String?
        var tlsInsecure: Bool?
    }

    struct ConflictEntry: Equatable, Identifiable {
        let relativePath: String
        let localURL: URL
        let conflictURL: URL?
        let localHash: String?
        let remoteHash: String?
        let remoteSize: Int64

        var id: String { relativePath }
    }

    private struct FileRecord: Codable {
        var hash: String
        var etag: String?
        var lastModified: String?
        var size: Int64
        var conflict: [String]?
        var conflictFile: String? = nil
        var localStamp: SyncFileStamp? = nil
    }

    private struct StateStore: Codable {
        var files: [String: FileRecord]
    }

    private static func supportRoot(_ override: URL? = nil) -> URL {
        override ?? MacPaths.root.appendingPathComponent("Support")
    }

    private static func configURL(support: URL? = nil) -> URL {
        supportRoot(support).appendingPathComponent(configFileName)
    }

    #if os(iOS) && canImport(Security)
    private static func saveKeychainSecret(_ secret: String, account: String) -> Bool {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: keychainService,
            kSecAttrAccount as String: account,
        ]
        SecItemDelete(query as CFDictionary)
        guard !secret.isEmpty else { return true }
        var item = query
        item[kSecValueData as String] = Data(secret.utf8)
        item[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
        return SecItemAdd(item as CFDictionary, nil) == errSecSuccess
    }

    private static func loadKeychainSecret(account: String) -> String? {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: keychainService,
            kSecAttrAccount as String: account,
            kSecReturnData as String: true,
            kSecMatchLimit as String: kSecMatchLimitOne,
        ]
        var result: AnyObject?
        guard SecItemCopyMatching(query as CFDictionary, &result) == errSecSuccess,
              let data = result as? Data else {
            return nil
        }
        return String(data: data, encoding: .utf8)
    }

    private static func deleteKeychainSecret(account: String) {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: keychainService,
            kSecAttrAccount as String: account,
        ]
        SecItemDelete(query as CFDictionary)
    }
    #endif

    static func loadConfig(support: URL? = nil) -> WebDavConfig {
        let url = configURL(support: support)
        guard let data = try? Data(contentsOf: url),
              let stored = try? JSONDecoder().decode(StoredConfig.self, from: data) else {
            return WebDavConfig()
        }
        var password = stored.passwordFallback ?? ""
        var sshKey = stored.sshPrivateKeyFallback ?? ""
        #if os(iOS) && canImport(Security)
        if support == nil {
            if let kc = loadKeychainSecret(account: keychainAccount) { password = kc }
            if let sk = loadKeychainSecret(account: keychainSshKeyAccount) { sshKey = sk }
        }
        #endif
        let proto = stored.syncProtocol.flatMap { $0.isEmpty ? nil : SyncProtocol.fromId($0) }
            ?? SyncProtocol.fromUrl(stored.serverUrl)
        return WebDavConfig(
            enabled: stored.enabled,
            autoSync: stored.autoSync,
            serverUrl: stored.serverUrl,
            username: stored.username,
            password: password,
            remotePath: stored.remotePath.isEmpty ? WebDavConfig.defaultRemotePath : stored.remotePath,
            lastSyncTime: stored.lastSyncTime,
            syncAllGames: stored.syncAllGames ?? true,
            selectedGames: (stored.selectedGames ?? []).filter { isSafeSegment($0) && !$0.hasPrefix(".") },
            syncProtocol: proto,
            smbDomain: stored.smbDomain ?? "",
            sshPrivateKey: sshKey,
            tlsInsecure: stored.tlsInsecure ?? false
        )
    }

    static func saveConfig(_ config: WebDavConfig, support: URL? = nil) throws {
        let normalizedUrl = config.normalizedServerUrl()
        let normalizedPath = config.normalizedRemotePath()
        let trimmedUser = config.username.trimmingCharacters(in: .whitespacesAndNewlines)
        let trimmedDomain = config.smbDomain.trimmingCharacters(in: .whitespacesAndNewlines)
        let trimmedKey = config.sshPrivateKey.trimmingCharacters(in: .whitespacesAndNewlines)
        let cleanSelected = Array(Set(config.selectedGames.map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
            .filter { isSafeSegment($0) && !$0.hasPrefix(".") }))
            .sorted { $0.localizedCaseInsensitiveCompare($1) == .orderedAscending }
        var passwordFallback: String? = config.password
        var sshKeyFallback: String? = trimmedKey.isEmpty ? nil : trimmedKey
        #if os(iOS) && canImport(Security)
        if support == nil {
            if saveKeychainSecret(config.password, account: keychainAccount) {
                passwordFallback = nil
            }
            if saveKeychainSecret(trimmedKey, account: keychainSshKeyAccount) {
                sshKeyFallback = nil
            }
        }
        #endif
        let stored = StoredConfig(
            enabled: config.enabled,
            autoSync: config.autoSync,
            serverUrl: normalizedUrl,
            username: trimmedUser,
            passwordFallback: passwordFallback,
            remotePath: normalizedPath.isEmpty ? WebDavConfig.defaultRemotePath : normalizedPath,
            lastSyncTime: config.lastSyncTime,
            syncAllGames: config.syncAllGames,
            selectedGames: cleanSelected,
            syncProtocol: config.syncProtocol.rawValue,
            smbDomain: trimmedDomain.isEmpty ? nil : trimmedDomain,
            sshPrivateKeyFallback: sshKeyFallback,
            tlsInsecure: config.tlsInsecure
        )
        let url = configURL(support: support)
        try FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        let data = try JSONEncoder().encode(stored)
        try data.write(to: url, options: .atomic)
        try? FileManager.default.setAttributes([.posixPermissions: 0o600], ofItemAtPath: url.path)
    }

    static func clearConfig(support: URL? = nil) {
        try? FileManager.default.removeItem(at: configURL(support: support))
        #if os(iOS) && canImport(Security)
        if support == nil {
            deleteKeychainSecret(account: keychainAccount)
            deleteKeychainSecret(account: keychainSshKeyAccount)
        }
        #endif
    }

    private static func makeTransport(config: WebDavConfig, timeout: TimeInterval) throws -> RemoteSaveTransport {
        if config.syncProtocol == .webdav {
            return try WebDavClient(config: config, timeout: timeout)
        }
        return try NativeSyncTransport(config: config, timeout: timeout)
    }

    static func testConnection(config: WebDavConfig) throws {
        let client = try makeTransport(config: config, timeout: 10)
        try client.testConnection(remoteRoot: config.normalizedRemotePath())
    }

    private static func sha256Hex(_ data: Data) -> String {
        SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }

    private static func isSafeSegment(_ name: String) -> Bool {
        !name.isEmpty && name != "." && name != ".." && !name.contains("/") && !name.contains("\\")
    }

    static func shouldIgnoreEntry(_ name: String) -> Bool {
        if name.isEmpty || name.hasPrefix(".") { return true }
        let lower = name.lowercased()
        if diagnosticLogs.contains(lower) { return true }
        if lower.hasSuffix(".hub-edit.bak") || lower.hasSuffix(".tmp") || lower.hasSuffix(".part") { return true }
        if lower.contains(".conflict-") { return true }
        return false
    }

    private static func stateURL(config: WebDavConfig, game: String, support: URL? = nil) -> URL {
        let gameHash = String(sha256Hex(Data(game.utf8)).prefix(24))
        return supportRoot(support)
            .appendingPathComponent("webdav_sync_state")
            .appendingPathComponent(config.serverFingerprint())
            .appendingPathComponent("\(gameHash).json")
    }

    private static func loadState(_ url: URL) -> [String: FileRecord] {
        guard let data = try? Data(contentsOf: url),
              let store = try? JSONDecoder().decode(StateStore.self, from: data) else {
            return [:]
        }
        return store.files
    }

    private static func saveState(_ records: [String: FileRecord], to url: URL) throws {
        try FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        let data = try JSONEncoder().encode(StateStore(files: records))
        try data.write(to: url, options: .atomic)
    }

    private static func scanLocalFiles(at root: URL) -> [String: URL] {
        let fm = FileManager.default
        guard fm.fileExists(atPath: root.path) else { return [:] }
        var out: [String: URL] = [:]
        let keys: [URLResourceKey] = [.isDirectoryKey, .isRegularFileKey, .isSymbolicLinkKey]
        func visit(_ dir: URL, _ prefix: String, _ depth: Int) {
            guard depth <= maxScanDepth,
                  let items = try? fm.contentsOfDirectory(at: dir, includingPropertiesForKeys: keys) else { return }
            for item in items {
                let name = item.lastPathComponent
                if shouldIgnoreEntry(name) || !isSafeSegment(name) { continue }
                guard let vals = try? item.resourceValues(forKeys: Set(keys)), vals.isSymbolicLink != true else { continue }
                let rel = prefix.isEmpty ? name : "\(prefix)/\(name)"
                if vals.isDirectory == true {
                    visit(item, rel, depth + 1)
                } else if vals.isRegularFile == true {
                    out[rel] = item
                }
            }
        }
        visit(root, "", 0)
        return out
    }

    private static func scanRemoteFiles(client: RemoteSaveTransport, remoteGamePath: String,
                                        isCancelled: () -> Bool) throws -> [String: WebDavEntry] {
        var out: [String: WebDavEntry] = [:]
        func visit(_ dir: String, _ prefix: String, _ depth: Int) throws {
            guard depth <= maxScanDepth, !isCancelled() else { return }
            guard let entries = try client.listDirectory(dir, parentRelPath: prefix, isCancelled: isCancelled) else { return }
            for entry in entries {
                if isCancelled() { return }
                if !isSafeSegment(entry.name) || shouldIgnoreEntry(entry.name) { continue }
                if entry.isDirectory {
                    try visit("\(dir)/\(entry.name)", entry.relativePath, depth + 1)
                } else {
                    out[entry.relativePath] = entry
                }
            }
        }
        try visit(remoteGamePath, "", 0)
        return out
    }

    private static func remoteMetadataMatches(_ entry: WebDavEntry, _ record: FileRecord) -> Bool {
        if record.conflict != nil { return false }
        if entry.size >= 0 && record.size >= 0 && entry.size != record.size { return false }
        if let e1 = entry.etag, !e1.isEmpty, let e2 = record.etag, !e2.isEmpty {
            return e1 == e2
        }
        if let m1 = entry.lastModified, !m1.isEmpty, let m2 = record.lastModified, !m2.isEmpty,
           entry.size >= 0, record.size >= 0 {
            return m1 == m2 && entry.size == record.size
        }
        return false
    }

    private static func safeTargetURL(root: URL, relPath: String) -> URL? {
        let parts = relPath.split(separator: "/").map(String.init)
        guard !parts.isEmpty, parts.allSatisfy(isSafeSegment) else { return nil }
        let base = root.resolvingSymlinksInPath().standardizedFileURL
        var target = base
        for part in parts {
            target = target.appendingPathComponent(part)
        }
        let resolved = target.resolvingSymlinksInPath().standardizedFileURL
        guard resolved.pathComponents.starts(with: base.pathComponents) else { return nil }
        return target
    }

    private static func checkedNoSymlinkURL(root: URL, relPath: String) throws -> URL {
        let fm = FileManager.default
        if (try? fm.destinationOfSymbolicLink(atPath: root.path)) != nil {
            throw SaveSync.Failure.unsafePath
        }
        let parts = relPath.split(separator: "/").map(String.init)
        guard !parts.isEmpty, parts.allSatisfy(isSafeSegment) else {
            throw SaveSync.Failure.unsafePath
        }
        var current = root
        for part in parts {
            current = current.appendingPathComponent(part)
            if (try? fm.destinationOfSymbolicLink(atPath: current.path)) != nil {
                throw SaveSync.Failure.unsafePath
            }
        }
        guard let target = safeTargetURL(root: root, relPath: relPath) else {
            throw SaveSync.Failure.unsafePath
        }
        return target
    }

    private static func isConflictCopyName(_ candidate: String, for originalLeaf: String) -> Bool {
        let leafURL = URL(fileURLWithPath: originalLeaf)
        let ext = leafURL.pathExtension
        let stem = leafURL.deletingPathExtension().lastPathComponent
        let dotExt = ext.isEmpty ? "" : ".\(ext)"
        let prefix = "\(stem).conflict-"
        guard candidate.hasPrefix(prefix) else { return false }
        if !dotExt.isEmpty && !candidate.hasSuffix(dotExt) { return false }
        guard candidate.count > prefix.count + dotExt.count else { return false }
        let start = candidate.index(candidate.startIndex, offsetBy: prefix.count)
        let end = candidate.index(candidate.endIndex, offsetBy: -dotExt.count)
        let middle = String(candidate[start..<end])
        return middle.range(of: #"^\d{8}-\d{6}(?:-\d+)?$"#, options: .regularExpression) != nil
    }

    private static func findConflictCopies(root: URL, relPath: String, recordedConflictRel: String?) -> [URL] {
        let fm = FileManager.default
        let base = root.resolvingSymlinksInPath().standardizedFileURL
        var out: [URL] = []
        var seen: Set<String> = []
        let keys: [URLResourceKey] = [.isRegularFileKey, .isSymbolicLinkKey, .contentModificationDateKey]

        func appendIfSafe(_ url: URL) {
            guard (try? fm.destinationOfSymbolicLink(atPath: url.path)) == nil,
                  let vals = try? url.resourceValues(forKeys: Set(keys)),
                  vals.isRegularFile == true,
                  vals.isSymbolicLink != true else { return }
            let resolved = url.resolvingSymlinksInPath().standardizedFileURL
            guard resolved.pathComponents.starts(with: base.pathComponents) else { return }
            if seen.insert(resolved.path).inserted {
                out.append(resolved)
            }
        }

        if let recorded = recordedConflictRel, !recorded.isEmpty,
           let recordedURL = try? checkedNoSymlinkURL(root: root, relPath: recorded) {
            appendIfSafe(recordedURL)
        }

        guard let target = safeTargetURL(root: root, relPath: relPath) else { return out }
        let parentDir = target.deletingLastPathComponent()
        let originalLeaf = target.lastPathComponent
        guard let children = try? fm.contentsOfDirectory(at: parentDir, includingPropertiesForKeys: keys) else {
            return out
        }
        let matching = children.filter { child in
            let name = child.lastPathComponent
            return isSafeSegment(name) && isConflictCopyName(name, for: originalLeaf)
        }.sorted { a, b in
            let dateA = (try? a.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
            let dateB = (try? b.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
            if dateA != dateB { return dateA > dateB }
            return a.lastPathComponent > b.lastPathComponent
        }
        for child in matching {
            appendIfSafe(child)
        }
        return out
    }

    private static func deleteConflictCopies(root: URL, relPath: String, recordedConflictRel: String?) {
        let fm = FileManager.default
        for copy in findConflictCopies(root: root, relPath: relPath, recordedConflictRel: recordedConflictRel) {
            try? fm.removeItem(at: copy)
        }
    }

    private static func backupLocalSaves(game: String, localDir: URL, documents: URL, support: URL?) throws {
        let manager = SaveManager(game: game, directoryURL: localDir, documents: documents, support: support) { _, _ in }
        try manager.backup()
    }

    private static func installData(_ data: Data, at target: URL, replacing original: Data? = nil,
                                    isCancelled: () -> Bool) throws {
        let fm = FileManager.default
        if isCancelled() { throw WebDavError.cancelled }
        let parent = target.deletingLastPathComponent()
        try fm.createDirectory(at: parent, withIntermediateDirectories: true)
        let staged = parent.appendingPathComponent(".\(UUID().uuidString).tmp")
        defer { try? fm.removeItem(at: staged) }
        try data.write(to: staged)
        // The game may have saved while GET, backup or staging was in progress.
        if let original {
            guard readStableData(target) == original else { throw SaveSync.Failure.targetChanged }
            if isCancelled() { throw WebDavError.cancelled }
            guard rename(staged.path, target.path) == 0 else {
                throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO)
            }
        } else {
            if isCancelled() { throw WebDavError.cancelled }
            // moveItem refuses to overwrite a newly created save.
            try fm.moveItem(at: staged, to: target)
        }
    }

    private static func uniqueConflictURL(root: URL, relPath: String) -> URL? {
        guard let original = safeTargetURL(root: root, relPath: relPath) else { return nil }
        let ext = original.pathExtension
        let stem = original.deletingPathExtension().lastPathComponent
        let parent = original.deletingLastPathComponent()
        let df = DateFormatter()
        df.locale = Locale(identifier: "en_US_POSIX")
        df.dateFormat = "yyyyMMdd-HHmmss"
        let stamp = df.string(from: Date())
        let suffix = ext.isEmpty ? "" : ".\(ext)"
        var candidate = parent.appendingPathComponent("\(stem).conflict-\(stamp)\(suffix)")
        var idx = 2
        while FileManager.default.fileExists(atPath: candidate.path) {
            candidate = parent.appendingPathComponent("\(stem).conflict-\(stamp)-\(idx)\(suffix)")
            idx += 1
        }
        return candidate
    }

    private static func readStableDataWithStamp(_ url: URL) -> (data: Data, stamp: SyncFileStamp)? {
        guard let before = SyncFileStamp.read(at: url),
              let data = try? Data(contentsOf: url),
              Int64(data.count) == before.size,
              SyncFileStamp.read(at: url) == before else {
            return nil
        }
        return (data, before)
    }

    private static func readStableData(_ url: URL) -> Data? {
        readStableDataWithStamp(url)?.data
    }

    @discardableResult
    static func sync(game: String, mode: SaveSync.Mode = .twoWay,
                     documents: URL? = nil, support: URL? = nil,
                     localDirectory: URL? = nil,
                     configOverride: WebDavConfig? = nil,
                     isCancelled: () -> Bool = { false }) throws -> SaveSync.Summary {
        guard !isCancelled(), isSafeSegment(game) else { return SaveSync.Summary() }
        let config = configOverride ?? loadConfig(support: support)
        guard config.isConfigured else { return SaveSync.Summary() }

        let root = documents ?? MacPaths.root
        let localDir = localDirectory ?? root.appendingPathComponent("Saves").appendingPathComponent(game)
        let client = try makeTransport(config: config, timeout: 10)
        return try syncGameInternal(
            client: client,
            config: config,
            game: game,
            localDir: localDir,
            documents: root,
            support: support,
            mode: mode,
            isCancelled: isCancelled
        )
    }

    static func availableGameKeys(gamesDir: URL? = nil, documents: URL? = nil, extraSelected: [String] = [],
                                  resolveGameKey: (URL) -> String = { $0.lastPathComponent }) -> [String] {
        let root = documents ?? MacPaths.root
        var keys: Set<String> = []
        for location in MacPaths.allSaveLocations(root: root) {
            if isSafeSegment(location.syncName) && !location.syncName.hasPrefix(".") {
                keys.insert(location.syncName)
            }
        }
        var scanGameDirs: [URL] = []
        if let gamesDir { scanGameDirs.append(gamesDir) }
        for engine in ["system3", "xsystem35", "xsystem4"] {
            scanGameDirs.append(root.appendingPathComponent("\(engine)/games"))
        }
        for dir in scanGameDirs {
            if let gameChildren = try? FileManager.default.contentsOfDirectory(at: dir, includingPropertiesForKeys: [.isDirectoryKey]) {
                for child in gameChildren {
                    let rawName = child.lastPathComponent
                    guard !rawName.hasPrefix("."), (try? child.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { continue }
                    let resolved = resolveGameKey(child)
                    if !resolved.hasPrefix("."), isSafeSegment(resolved) {
                        keys.insert(resolved)
                    }
                }
            }
        }
        for sel in extraSelected where isSafeSegment(sel) && !sel.hasPrefix(".") {
            keys.insert(sel)
        }
        return keys.sorted { $0.localizedCaseInsensitiveCompare($1) == .orderedAscending }
    }

    @discardableResult
    static func syncAll(mode: SaveSync.Mode = .twoWay,
                        documents: URL? = nil, support: URL? = nil,
                        configOverride: WebDavConfig? = nil,
                        isCancelled: () -> Bool = { false }) throws -> SaveSync.Summary {
        let config = configOverride ?? loadConfig(support: support)
        guard config.isConfigured else { throw WebDavError.invalidURL }
        let client = try makeTransport(config: config, timeout: 12)
        let root = documents ?? MacPaths.root
        let savesRoot = root.appendingPathComponent("Saves")

        var localDirs: [String: URL] = [:]
        for location in MacPaths.allSaveLocations(root: root) {
            if localDirs[location.syncName] == nil {
                localDirs[location.syncName] = location.directory
            }
        }

        let remoteRoot = String(config.normalizedRemotePath().drop(while: { $0 == "/" }))
        var remoteGames: Set<String> = []
        if mode == .twoWay && config.syncAllGames, let entries = try client.listDirectory(remoteRoot, isCancelled: isCancelled) {
            for entry in entries where entry.isDirectory && isSafeSegment(entry.name) && !entry.name.hasPrefix(".") {
                remoteGames.insert(entry.name)
            }
        }

        let allGames: [String]
        if config.syncAllGames {
            allGames = Set(localDirs.keys).union(remoteGames).sorted { $0.localizedCaseInsensitiveCompare($1) == .orderedAscending }
        } else {
            allGames = Array(Set(config.selectedGames.filter { isSafeSegment($0) && !$0.hasPrefix(".") }))
                .sorted { $0.localizedCaseInsensitiveCompare($1) == .orderedAscending }
        }
        var total = SaveSync.Summary()
        for game in allGames {
            if isCancelled() { break }
            let localDir = localDirs[game] ?? savesRoot.appendingPathComponent(game)
            let part = try syncGameInternal(
                client: client,
                config: config,
                game: game,
                localDir: localDir,
                documents: root,
                support: support,
                mode: mode,
                isCancelled: isCancelled
            )
            total.pulled += part.pulled
            total.pushed += part.pushed
            total.conflicts += part.conflicts
            total.skipped += part.skipped
        }
        return total
    }

    static func listConflicts(
        game: String,
        documents: URL? = nil,
        support: URL? = nil,
        localDirectory: URL? = nil,
        configOverride: WebDavConfig? = nil
    ) -> [ConflictEntry] {
        guard isSafeSegment(game) else { return [] }
        let config = configOverride ?? loadConfig(support: support)
        guard config.isConfigured else { return [] }
        let root = documents ?? MacPaths.root
        let localDir = localDirectory ?? root.appendingPathComponent("Saves").appendingPathComponent(game)
        let stateFile = stateURL(config: config, game: game, support: support)
        let records = loadState(stateFile)
        return records
            .filter { $0.value.conflict != nil }
            .sorted { $0.key < $1.key }
            .compactMap { relPath, rec in
                guard let localURL = safeTargetURL(root: localDir, relPath: relPath) else { return nil }
                let conflictURL = findConflictCopies(root: localDir, relPath: relPath, recordedConflictRel: rec.conflictFile).first
                let pair = rec.conflict ?? []
                let localHash = pair.count > 0 && !pair[0].isEmpty ? pair[0] : nil
                let remoteHash = pair.count > 1 && !pair[1].isEmpty ? pair[1] : nil
                return ConflictEntry(
                    relativePath: relPath,
                    localURL: localURL,
                    conflictURL: conflictURL,
                    localHash: localHash,
                    remoteHash: remoteHash,
                    remoteSize: rec.size
                )
            }
    }

    static func conflictedPaths(
        game: String,
        documents: URL? = nil,
        support: URL? = nil,
        localDirectory: URL? = nil,
        configOverride: WebDavConfig? = nil
    ) -> [String] {
        listConflicts(
            game: game,
            documents: documents,
            support: support,
            localDirectory: localDirectory,
            configOverride: configOverride
        ).map(\.relativePath)
    }

    static func resolveConflictKeepLocal(
        game: String,
        path relPath: String,
        documents: URL? = nil,
        support: URL? = nil,
        localDirectory: URL? = nil,
        configOverride: WebDavConfig? = nil,
        isCancelled: () -> Bool = { false }
    ) throws {
        if isCancelled() { throw WebDavError.cancelled }
        guard isSafeSegment(game) else { throw SaveSync.Failure.unsafePath }
        let config = configOverride ?? loadConfig(support: support)
        guard config.isConfigured else { throw WebDavError.invalidURL }
        let root = documents ?? MacPaths.root
        let localDir = localDirectory ?? root.appendingPathComponent("Saves").appendingPathComponent(game)
        let localURL = try checkedNoSymlinkURL(root: localDir, relPath: relPath)
        guard let localSnap = readStableDataWithStamp(localURL) else { throw SaveSync.Failure.targetChanged }
        let localData = localSnap.data
        let localHash = sha256Hex(localData)

        let remoteRoot = String(config.normalizedRemotePath().drop(while: { $0 == "/" }))
        let remoteGamePath = remoteRoot.isEmpty ? game : "\(remoteRoot)/\(game)"
        let remoteFilePath = "\(remoteGamePath)/\(relPath)"
        let parentParts = relPath.split(separator: "/").dropLast()
        let remoteParentDir = parentParts.isEmpty ? remoteGamePath : "\(remoteGamePath)/\(parentParts.joined(separator: "/"))"

        let client = try makeTransport(config: config, timeout: 12)
        try client.ensureDirectory(remoteParentDir, isCancelled: isCancelled)
        let uploaded = try client.upload(
            remoteFilePath,
            data: localData,
            expectedEtag: nil,
            createOnly: false,
            isCancelled: isCancelled
        )
        let hasUploadMeta = (uploaded.etag != nil && !uploaded.etag!.isEmpty) ||
            (uploaded.lastModified != nil && !uploaded.lastModified!.isEmpty)

        let stateFile = stateURL(config: config, game: game, support: support)
        var records = loadState(stateFile)
        let previousConflictFile = records[relPath]?.conflictFile
        records[relPath] = FileRecord(
            hash: localHash,
            etag: uploaded.etag,
            lastModified: uploaded.lastModified,
            size: hasUploadMeta ? Int64(localData.count) : -1,
            conflict: nil,
            conflictFile: nil,
            localStamp: localSnap.stamp
        )
        try saveState(records, to: stateFile)
        deleteConflictCopies(root: localDir, relPath: relPath, recordedConflictRel: previousConflictFile)
    }

    static func resolveConflictKeepCloud(
        game: String,
        path relPath: String,
        documents: URL? = nil,
        support: URL? = nil,
        localDirectory: URL? = nil,
        configOverride: WebDavConfig? = nil,
        isCancelled: () -> Bool = { false }
    ) throws {
        if isCancelled() { throw WebDavError.cancelled }
        guard isSafeSegment(game) else { throw SaveSync.Failure.unsafePath }
        let config = configOverride ?? loadConfig(support: support)
        guard config.isConfigured else { throw WebDavError.invalidURL }
        let root = documents ?? MacPaths.root
        let localDir = localDirectory ?? root.appendingPathComponent("Saves").appendingPathComponent(game)
        let targetURL = try checkedNoSymlinkURL(root: localDir, relPath: relPath)
        let fm = FileManager.default
        let originalData: Data?
        if fm.fileExists(atPath: targetURL.path) {
            guard let stable = readStableData(targetURL) else { throw SaveSync.Failure.targetChanged }
            originalData = stable
        } else {
            originalData = nil
        }

        let remoteRoot = String(config.normalizedRemotePath().drop(while: { $0 == "/" }))
        let remoteGamePath = remoteRoot.isEmpty ? game : "\(remoteRoot)/\(game)"
        let remoteFilePath = "\(remoteGamePath)/\(relPath)"
        let parentParts = relPath.split(separator: "/").dropLast()
        let remoteParentDir = parentParts.isEmpty ? remoteGamePath : "\(remoteGamePath)/\(parentParts.joined(separator: "/"))"
        let leaf = (relPath as NSString).lastPathComponent

        let client = try makeTransport(config: config, timeout: 12)
        guard let fresh = try client.listDirectory(remoteParentDir, isCancelled: isCancelled)?
            .first(where: { !$0.isDirectory && $0.name == leaf }) else {
            throw WebDavError.httpStatus(404, "GET")
        }
        let remoteData = try client.download(remoteFilePath, expected: fresh, isCancelled: isCancelled)
        if isCancelled() { throw WebDavError.cancelled }
        let remoteHash = sha256Hex(remoteData)

        try backupLocalSaves(game: game, localDir: localDir, documents: root, support: support)
        try installData(remoteData, at: targetURL, replacing: originalData, isCancelled: isCancelled)

        let stateFile = stateURL(config: config, game: game, support: support)
        var records = loadState(stateFile)
        let previousConflictFile = records[relPath]?.conflictFile
        records[relPath] = FileRecord(
            hash: remoteHash,
            etag: fresh.etag,
            lastModified: fresh.lastModified,
            size: Int64(remoteData.count),
            conflict: nil,
            conflictFile: nil,
            localStamp: SyncFileStamp.read(at: targetURL)
        )
        try saveState(records, to: stateFile)
        deleteConflictCopies(root: localDir, relPath: relPath, recordedConflictRel: previousConflictFile)
    }

    private static func syncGameInternal(client: RemoteSaveTransport, config: WebDavConfig,
                                         game: String, localDir: URL,
                                         documents: URL, support: URL?,
                                         mode: SaveSync.Mode,
                                         isCancelled: () -> Bool) throws -> SaveSync.Summary {
        var summary = SaveSync.Summary()
        guard !isCancelled(), isSafeSegment(game) else { return summary }
        let remoteRoot = String(config.normalizedRemotePath().drop(while: { $0 == "/" }))
        let remoteGamePath = remoteRoot.isEmpty ? game : "\(remoteRoot)/\(game)"

        let localFiles = scanLocalFiles(at: localDir)
        let remoteFiles = try scanRemoteFiles(client: client, remoteGamePath: remoteGamePath, isCancelled: isCancelled)
        if isCancelled() || (localFiles.isEmpty && remoteFiles.isEmpty) { return summary }

        let stateFile = stateURL(config: config, game: game, support: support)
        var records = loadState(stateFile)
        var stateDirty = false
        var backedUp = false
        var ensuredDirs: Set<String> = []

        func ensureRemoteParent(_ relPath: String) throws {
            let parts = relPath.split(separator: "/").dropLast()
            let targetDir = parts.isEmpty ? remoteGamePath : "\(remoteGamePath)/\(parts.joined(separator: "/"))"
            if ensuredDirs.insert(targetDir).inserted {
                try client.ensureDirectory(targetDir, isCancelled: isCancelled)
            }
        }

        func install(_ data: Data, at target: URL, replacing original: Data? = nil) throws {
            try installData(data, at: target, replacing: original, isCancelled: isCancelled)
        }

        func recordConflict(relPath: String, base: FileRecord?, localHash: String,
                            remoteData: Data, remoteHash: String, etag: String?, lastMod: String?) throws {
            if mode == .twoWay {
                let pair = [localHash, remoteHash]
                if base?.conflict != pair, let conflictURL = uniqueConflictURL(root: localDir, relPath: relPath) {
                    try install(remoteData, at: conflictURL)
                    let parentRel = (relPath as NSString).deletingLastPathComponent
                    let conflictRel = parentRel.isEmpty ? conflictURL.lastPathComponent : "\(parentRel)/\(conflictURL.lastPathComponent)"
                    records[relPath] = FileRecord(hash: base?.hash ?? "", etag: etag, lastModified: lastMod, size: Int64(remoteData.count), conflict: pair, conflictFile: conflictRel)
                    stateDirty = true
                }
            }
            summary.conflicts += 1
        }

        func uploadWithConflictCheck(relPath: String, localData: Data, localHash: String,
                                     localStamp: SyncFileStamp?,
                                     base: FileRecord?, expectedEtag: String?, createOnly: Bool) throws {
            try ensureRemoteParent(relPath)
            do {
                let (etag, lastMod) = try client.upload(
                    "\(remoteGamePath)/\(relPath)",
                    data: localData,
                    expectedEtag: expectedEtag,
                    createOnly: createOnly,
                    isCancelled: isCancelled
                )
                records[relPath] = FileRecord(hash: localHash, etag: etag, lastModified: lastMod, size: Int64(localData.count), conflict: nil, localStamp: localStamp)
                stateDirty = true
                summary.pushed += 1
            } catch WebDavError.httpStatus(412, _) {
                // A failed conditional PUT invalidates the previous size and ETag.
                let path = "\(remoteGamePath)/\(relPath)"
                let parent = (path as NSString).deletingLastPathComponent
                let name = (path as NSString).lastPathComponent
                guard let fresh = try client.listDirectory(parent, isCancelled: isCancelled)?
                    .first(where: { !$0.isDirectory && $0.name == name }) else {
                    throw WebDavError.httpStatus(412, "PUT")
                }
                let remoteData = try client.download(path, expected: fresh, isCancelled: isCancelled)
                let remoteHash = sha256Hex(remoteData)
                if remoteHash == localHash {
                    records[relPath] = FileRecord(hash: localHash, etag: nil, lastModified: nil, size: Int64(remoteData.count), conflict: nil, localStamp: localStamp)
                    stateDirty = true
                } else {
                    try recordConflict(relPath: relPath, base: base, localHash: localHash,
                                       remoteData: remoteData, remoteHash: remoteHash, etag: nil, lastMod: nil)
                }
            }
        }

        let syncNowSec = Int64(Date().timeIntervalSince1970)
        func syncPath(_ relPath: String) throws {
            let localURL = localFiles[relPath]
            let remoteEntry = remoteFiles[relPath]
            if mode == .uploadOnly && localURL == nil { return }

            let base = records[relPath]
            if let localURL, let remoteEntry {
                let remoteMetaUnchanged = base.map { remoteMetadataMatches(remoteEntry, $0) } ?? false
                if let base, remoteMetaUnchanged, !base.hash.isEmpty,
                   let cachedStamp = base.localStamp,
                   let currentStamp = SyncFileStamp.read(at: localURL),
                   currentStamp == cachedStamp,
                   currentStamp.isTrusted(nowSec: syncNowSec) {
                    return
                }
                guard let localSnap = readStableDataWithStamp(localURL) else {
                    summary.skipped += 1
                    return
                }
                let localData = localSnap.data
                let localStamp = localSnap.stamp
                let localHash = sha256Hex(localData)
                let localChanged = (base == nil || localHash != base?.hash)

                if !localChanged && remoteMetaUnchanged {
                    if base?.localStamp != localStamp {
                        records[relPath]?.localStamp = localStamp
                        stateDirty = true
                    }
                    return
                }
                if localChanged && remoteMetaUnchanged {
                    try uploadWithConflictCheck(relPath: relPath, localData: localData, localHash: localHash,
                                                localStamp: localStamp,
                                                base: base, expectedEtag: remoteEntry.etag, createOnly: false)
                    return
                }

                let remoteData = try client.download("\(remoteGamePath)/\(relPath)", expected: remoteEntry, isCancelled: isCancelled)
                let remoteHash = sha256Hex(remoteData)
                if remoteHash == localHash {
                    records[relPath] = FileRecord(hash: localHash, etag: remoteEntry.etag, lastModified: remoteEntry.lastModified, size: Int64(remoteData.count), conflict: nil, localStamp: localStamp)
                    stateDirty = true
                    return
                }

                let remoteChanged = (base == nil || remoteHash != base?.hash)
                if localChanged && remoteChanged {
                    try recordConflict(relPath: relPath, base: base, localHash: localHash,
                                       remoteData: remoteData, remoteHash: remoteHash,
                                       etag: remoteEntry.etag, lastMod: remoteEntry.lastModified)
                    return
                }

                if remoteChanged {
                    guard mode == .twoWay else { return }
                    if !backedUp {
                        try backupLocalSaves(game: game, localDir: localDir, documents: documents, support: support)
                        backedUp = true
                    }
                    guard let target = safeTargetURL(root: localDir, relPath: relPath) else { return }
                    try install(remoteData, at: target, replacing: localData)
                    records[relPath] = FileRecord(hash: remoteHash, etag: remoteEntry.etag, lastModified: remoteEntry.lastModified, size: Int64(remoteData.count), conflict: nil, localStamp: SyncFileStamp.read(at: target))
                    stateDirty = true
                    summary.pulled += 1
                } else if localChanged {
                    try uploadWithConflictCheck(relPath: relPath, localData: localData, localHash: localHash,
                                                localStamp: localStamp,
                                                base: base, expectedEtag: remoteEntry.etag, createOnly: false)
                }
            } else if let localURL {
                guard let localSnap = readStableDataWithStamp(localURL) else {
                    summary.skipped += 1
                    return
                }
                let localData = localSnap.data
                let localHash = sha256Hex(localData)
                try uploadWithConflictCheck(relPath: relPath, localData: localData, localHash: localHash,
                                            localStamp: localSnap.stamp,
                                            base: base, expectedEtag: nil, createOnly: true)
            } else if let remoteEntry, mode == .twoWay {
                guard let target = safeTargetURL(root: localDir, relPath: relPath) else { return }
                let remoteData = try client.download("\(remoteGamePath)/\(relPath)", expected: remoteEntry, isCancelled: isCancelled)
                let remoteHash = sha256Hex(remoteData)
                try install(remoteData, at: target)
                records[relPath] = FileRecord(hash: remoteHash, etag: remoteEntry.etag, lastModified: remoteEntry.lastModified, size: Int64(remoteData.count), conflict: nil, localStamp: SyncFileStamp.read(at: target))
                stateDirty = true
                summary.pulled += 1
            }
        }

        do {
            for relPath in Set(localFiles.keys).union(remoteFiles.keys).sorted() {
                if isCancelled() { break }
                try syncPath(relPath)
            }
        } catch {
            // Preserve completed conflict copies on retry without masking the original error.
            if stateDirty { try? saveState(records, to: stateFile) }
            throw error
        }
        if stateDirty {
            try saveState(records, to: stateFile)
        }
        return summary
    }
}
