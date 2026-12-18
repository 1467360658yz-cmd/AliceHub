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
    static func run(_ arguments: [String]) -> (Int32, String) {
        let process = Process()
        process.executableURL = Bundle.main.executableURL?.deletingLastPathComponent().appendingPathComponent("xsystem4")
        process.arguments = ["--mac-tool"] + arguments
        let pipe = Pipe(); process.standardOutput = pipe; process.standardError = FileHandle.nullDevice
        do { try process.run(); let data = pipe.fileHandleForReading.readDataToEndOfFile(); process.waitUntilExit(); return (process.terminationStatus, String(data: data, encoding: .utf8) ?? "") }
        catch { return (-1, error.localizedDescription) }
    }
    static func text(_ args: [String]) -> String? { let result = run(args); return result.0 == 0 ? result.1 : nil }
    static func succeeded(_ args: [String]) -> Bool { run(args).0 == 0 }
}
func savedata_file_has_xsystem4_only_state(_ path: String) -> Bool { MacEngineTool.succeeded(["has-state", path]) }
func savedata_export_pc_file_with_ain(_ source: String, _ destination: String, _ ain: String?) -> Bool { MacEngineTool.succeeded(["export-pc", source, destination, ain ?? ""]) }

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
