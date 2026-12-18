import AppKit
import SwiftUI
import UniformTypeIdentifiers


struct MacFilePanel: View {
    var folder = false
    var multiple = false
    var contentTypes: [UTType] = []
    var exportURL: URL? = nil
    let selected: ([URL]) -> Void
    @Environment(\.dismiss) private var dismiss
    @State private var opened = false
    @State private var error: String?
    var body: some View {
        VStack { ProgressView(); if let error { Text(error); Button(macLocalized("關閉")) { selected([]); dismiss() } } }
            .frame(width: 420, height: 160)
            .onAppear {
                guard !opened else { return }; opened = true
                DispatchQueue.main.async {
                    if let exportURL {
                        let panel = NSSavePanel(); panel.nameFieldStringValue = exportURL.lastPathComponent
                        if let type = UTType(filenameExtension: exportURL.pathExtension) { panel.allowedContentTypes = [type] }
                        panel.begin { response in
                            guard response == .OK, let url = panel.url else { selected([]); dismiss(); return }
                            do {
                                try MacFileExport.copyAtomically(from: exportURL, to: url)
                                selected([url]); dismiss()
                            } catch { self.error = error.localizedDescription }
                        }
                    } else {
                        let panel = NSOpenPanel(); panel.canChooseFiles = !folder; panel.canChooseDirectories = folder; panel.allowsMultipleSelection = multiple
                        if !contentTypes.isEmpty { panel.allowedContentTypes = contentTypes }
                        panel.begin { response in selected(response == .OK ? panel.urls : []); dismiss() }
                    }
                }
            }
    }
}

struct HubUpdateSheet: View {
    let release: UpdateCheck.ReleaseInfo
    @Environment(\.dismiss) private var dismiss
    private var formattedSize: String? {
        guard release.ipaSize > 0 else { return nil }
        return ByteCountFormatter.string(fromByteCount: release.ipaSize, countStyle: .file)
    }
    var body: some View { ScrollView { VStack(alignment: .leading, spacing: 16) {
        Text(release.title).font(.title)
        HStack(spacing: 12) {
            Text("\(UpdateCheck.currentVersionLabel) → \(release.tag)").foregroundStyle(.secondary)
            if let size = formattedSize {
                Text("· \(size)").foregroundStyle(.secondary)
            }
        }.font(.subheadline)
        ReleaseNotesView(
            notes: release.notes,
            sectionTitle: "更新内容",
            fallback: macLocalized("新版本已就緒，可下載 macOS 更新包或前往發行頁查看詳情。")
        ).textSelection(.enabled)
        Text(macLocalized("下載解壓後將 AliceHub 拖入「應用程式」資料夾即可完成更新。"))
            .font(.callout).foregroundStyle(.secondary)
        HStack(spacing: 16) {
            if let downloadURL = release.ipaURLs.first {
                Link(macLocalized("下載 macOS 更新包"), destination: downloadURL)
            }
            Link(macLocalized("開啟發行頁"), destination: release.releaseURL)
            Spacer()
            Button(macLocalized("完成")) { dismiss() }
        }
    }.padding(24) }.frame(minWidth: 620, minHeight: 440) }
}

enum MacEngineTool {
    struct ExportPCJob: Codable, Sendable {
        let source: String
        let destination: String
    }

    struct ExportPCResult: Codable, Sendable {
        let ok: Bool
        let hasXSystem4OnlyState: Bool
    }

    private static let gd11Magic = Data([0x47, 0x44, 0x01, 0x01])
    private static let x4ssMagic = Data([0x58, 0x34, 0x53, 0x53])

    private static func fileMagicHeader(atPath path: String) -> Data? {
        guard let handle = FileHandle(forReadingAtPath: path) else { return nil }
        defer { try? handle.close() }
        return (try? handle.read(upToCount: 4)) ?? nil
    }

    static func isGD11File(_ path: String) -> Bool {
        fileMagicHeader(atPath: path) == gd11Magic
    }

    static func needsEngineExport(_ path: String) -> Bool {
        guard let header = fileMagicHeader(atPath: path) else { return false }
        return header == gd11Magic || header == x4ssMagic
    }

    static func run(_ arguments: [String], stdin: Data? = nil) -> (Int32, String) {
        let process = Process()
        process.executableURL = Bundle.main.executableURL?.deletingLastPathComponent().appendingPathComponent("xsystem4")
        process.arguments = ["--mac-tool"] + arguments
        let outPipe = Pipe()
        process.standardOutput = outPipe
        process.standardError = FileHandle.nullDevice
        var stdinFileURL: URL? = nil
        var stdinHandle: FileHandle? = nil
        defer {
            if let handle = stdinHandle {
                try? handle.close()
            }
            if let url = stdinFileURL {
                try? FileManager.default.removeItem(at: url)
            }
        }
        do {
            if let stdin {
                let tempURL = FileManager.default.temporaryDirectory
                    .appendingPathComponent(".alicehub-tool-stdin-\(UUID().uuidString).tmp")
                try stdin.write(to: tempURL, options: .atomic)
                stdinFileURL = tempURL
                let handle = try FileHandle(forReadingFrom: tempURL)
                stdinHandle = handle
                process.standardInput = handle
            }
            try process.run()
            let data = outPipe.fileHandleForReading.readDataToEndOfFile()
            process.waitUntilExit()
            return (process.terminationStatus, String(data: data, encoding: .utf8) ?? "")
        } catch {
            return (-1, error.localizedDescription)
        }
    }

    static func text(_ args: [String]) -> String? { let result = run(args); return result.0 == 0 ? result.1 : nil }
    static func succeeded(_ args: [String]) -> Bool { run(args).0 == 0 }

    /// Exports and inspects multiple save files in a single `xsystem4 --mac-tool export-pc-batch`
    /// subprocess instead of 2*N spawns, fast-pathing plain files locally and falling back to
    /// single-file tool invocations when an older engine binary lacks `export-pc-batch`.
    static func exportPCBatch(_ jobs: [ExportPCJob], ain: String?) -> [ExportPCResult] {
        guard !jobs.isEmpty else { return [] }
        var results = Array(repeating: ExportPCResult(ok: false, hasXSystem4OnlyState: false), count: jobs.count)
        var engineIndices: [Int] = []
        var engineJobs: [ExportPCJob] = []

        for (index, job) in jobs.enumerated() {
            if !needsEngineExport(job.source) {
                let copied: Bool
                do {
                    try MacFileExport.copyAtomically(
                        from: URL(fileURLWithPath: job.source),
                        to: URL(fileURLWithPath: job.destination)
                    )
                    copied = true
                } catch {
                    copied = false
                }
                results[index] = ExportPCResult(ok: copied, hasXSystem4OnlyState: false)
            } else {
                engineIndices.append(index)
                engineJobs.append(job)
            }
        }

        guard !engineJobs.isEmpty else { return results }

        if let payload = try? JSONEncoder().encode(engineJobs) {
            let (status, stdout) = run(["export-pc-batch", ain ?? ""], stdin: payload)
            if status == 0,
               let parsed = try? JSONDecoder().decode([ExportPCResult].self, from: Data(stdout.utf8)),
               parsed.count == engineJobs.count {
                for (offset, originalIndex) in engineIndices.enumerated() {
                    results[originalIndex] = parsed[offset]
                }
                return results
            }
        }

        for (offset, originalIndex) in engineIndices.enumerated() {
            let job = engineJobs[offset]
            let ok = succeeded(["export-pc", job.source, job.destination, ain ?? ""])
            let hasOnlyState = ok && savedata_file_has_xsystem4_only_state(job.destination)
            results[originalIndex] = ExportPCResult(ok: ok, hasXSystem4OnlyState: hasOnlyState)
        }
        return results
    }

    final class ExportPCSession {
        private let stagingDirectory: URL
        private let ain: String?
        private let lock = NSLock()
        private var preExported: [String: (stagedURL: URL, ok: Bool, hasXSystem4OnlyState: Bool)] = [:]
        private var destinationState: [String: Bool] = [:]

        init(sources: [URL], ain: String?) {
            self.ain = ain
            self.stagingDirectory = FileManager.default.temporaryDirectory
                .appendingPathComponent("alicehub-export-batch-\(UUID().uuidString)", isDirectory: true)
            guard !sources.isEmpty else { return }
            do {
                try FileManager.default.createDirectory(at: stagingDirectory, withIntermediateDirectories: true)
            } catch {
                return
            }
            var uniqueSources: [URL] = []
            var seen: Set<String> = []
            for source in sources {
                let key = source.standardizedFileURL.path
                if seen.insert(key).inserted {
                    uniqueSources.append(source)
                }
            }
            let jobs: [ExportPCJob] = uniqueSources.enumerated().map { idx, source in
                ExportPCJob(
                    source: source.path,
                    destination: stagingDirectory.appendingPathComponent("item-\(idx)").path
                )
            }
            let results = MacEngineTool.exportPCBatch(jobs, ain: ain)
            lock.lock()
            for (idx, source) in uniqueSources.enumerated() where idx < results.count {
                let key = source.standardizedFileURL.path
                let res = results[idx]
                preExported[key] = (
                    stagedURL: URL(fileURLWithPath: jobs[idx].destination),
                    ok: res.ok,
                    hasXSystem4OnlyState: res.hasXSystem4OnlyState
                )
            }
            lock.unlock()
        }

        deinit {
            cleanup()
        }

        func convert(source: URL, destination: URL) -> Bool {
            let key = source.standardizedFileURL.path
            lock.lock()
            let cached = preExported[key]
            lock.unlock()
            if let cached {
                guard cached.ok else { return false }
                do {
                    try MacFileExport.copyAtomically(from: cached.stagedURL, to: destination)
                    lock.lock()
                    destinationState[destination.standardizedFileURL.path] = cached.hasXSystem4OnlyState
                    lock.unlock()
                    return true
                } catch {
                    return false
                }
            }
            return savedata_export_pc_file_with_ain(source.path, destination.path, ain)
        }

        func hasXSystem4OnlyState(at destination: URL) -> Bool {
            let key = destination.standardizedFileURL.path
            lock.lock()
            let cached = destinationState[key]
            lock.unlock()
            if let cached { return cached }
            return savedata_file_has_xsystem4_only_state(destination.path)
        }

        func cleanup() {
            try? FileManager.default.removeItem(at: stagingDirectory)
        }
    }
}
func savedata_file_has_xsystem4_only_state(_ path: String) -> Bool {
    guard MacEngineTool.isGD11File(path) else { return false }
    return MacEngineTool.succeeded(["has-state", path])
}
func savedata_export_pc_file_with_ain(_ source: String, _ destination: String, _ ain: String?) -> Bool {
    if !MacEngineTool.needsEngineExport(source) {
        do {
            try MacFileExport.copyAtomically(from: URL(fileURLWithPath: source), to: URL(fileURLWithPath: destination))
            return true
        } catch {
            return false
        }
    }
    return MacEngineTool.succeeded(["export-pc", source, destination, ain ?? ""])
}

struct MacOnlineTerms: View {
    let agree: () -> Void
    @Environment(\.dismiss) private var dismiss
    private var available: NSRect { (NSApp.keyWindow?.screen ?? NSScreen.main)?.visibleFrame ?? NSRect(x: 0, y: 0, width: 1024, height: 768) }
    var body: some View {
        VStack(spacing: 0) {
            HStack { Text(hubText("免责声明与使用条款")).font(.title2.bold()); Spacer() }.padding(20)
            Divider()
            ScrollView {
                Text(hubText(OnlineInstall.disclaimer))
                    .font(.body).lineSpacing(5).textSelection(.enabled)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .fixedSize(horizontal: false, vertical: true).padding(20)
            }
            Divider()
            HStack {
                Spacer()
                Button(macLocalized("取消"), role: .cancel) { dismiss() }.keyboardShortcut(.cancelAction)
                Button(hubText("已阅读并同意"), action: agree).buttonStyle(.borderedProminent)
            }.padding(16)
        }
        .frame(width: min(680, max(320, available.width - 100)), height: min(640, max(320, available.height - 140)))
    }
}

/// Lists and navigation containers have no useful intrinsic height in a macOS sheet.
/// Give page sheets an explicit, screen-bounded viewport; their content still scrolls.
struct MacSheetSize: ViewModifier {
    func body(content: Content) -> some View {
        let available = (NSApp.keyWindow?.screen ?? NSScreen.main)?.visibleFrame.size ?? NSSize(width: 1024, height: 768)
        content.frame(width: min(720, max(320, available.width - 120)),
                      height: min(640, max(320, available.height - 160)))
    }
}
