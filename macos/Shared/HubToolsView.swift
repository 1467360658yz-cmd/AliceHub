// Adapted from ios/App/HubToolsView.swift by macos/Scripts/port-pages.py
import SwiftUI
import WebKit
#if os(macOS)
import Darwin
#endif

struct HubCacheView: View {
    let games: URL
    @Binding var busy: Bool
    @State private var sizes: (routine: Int64, downloads: Int64)?
    @State private var confirm: Choice?
    @State private var result: String?

    private enum Choice: Int, Identifiable {
        case routine, all
        var id: Int { rawValue }
    }

    private var cache: HubCacheFiles {
        HubCacheFiles(caches: MacPaths.caches, games: games, allowedRoot: MacPaths.root)
    }

    var body: some View {
        List {
            if let sizes {
                Section("缓存") {
                    LabeledCacheSize(title: "临时文件", bytes: sizes.routine)
                    LabeledCacheSize(title: "下载缓存", bytes: sizes.downloads)
                }.listRowBackground(HubTheme.surface)
                Section {
                    Button { confirm = .routine } label: {
                        HubActionLabel(title: "清理临时文件", symbol: "trash", destructive: true, navigates: false)
                    }.buttonStyle(.plain)
                    if sizes.downloads > 0 {
                        Button { confirm = .all } label: {
                            HubActionLabel(title: "清理全部缓存", symbol: "trash", destructive: true, navigates: false)
                        }.buttonStyle(.plain)
                    }
                }.listRowBackground(HubTheme.surface)
            } else {
                ProgressView()
            }
        }
        .listStyle(.inset).modifier(HubListStyle())
        .navigationTitle(hubText("清理缓存"))

        .disabled(busy)
        .task { await scan() }
        .alert("清理缓存", isPresented: Binding(get: { confirm != nil }, set: { if !$0 { confirm = nil } }), presenting: confirm) { choice in
            Button("取消", role: .cancel) {}
            Button("清理", role: .destructive) { Task { await clear(choice) } }
        } message: { choice in
            Text(hubText(choice == .all ? "未完成的下载将从头开始。游戏和存档不会被删除。" : "保留下载进度、游戏和存档。"))
        }
        .alert("清理缓存", isPresented: Binding(get: { result != nil }, set: { if !$0 { result = nil } })) {
            Button("好", role: .cancel) {}
        } message: { Text(result ?? "") }
    }

    @MainActor private func scan() async {
        let cache = cache
        sizes = await Task.detached(priority: .utility) {
            let routineTargets = cache.targets(includeDownloads: false)
            let routinePaths = Set(routineTargets.map { $0.standardizedFileURL.path })
            let downloadTargets = cache.targets(includeDownloads: true)
                .filter { !routinePaths.contains($0.standardizedFileURL.path) }
            let routine = cache.size(of: routineTargets)
            let downloads = cache.size(of: downloadTargets)
            return (routine, downloads)
        }.value
    }

    @MainActor private func clear(_ choice: Choice) async {
        guard !busy else { return }
        if HubTransferActivity.isActive {
            result = hubText("正在下载或导入中，请完成后再清理缓存。")
            return
        }
        busy = true
        defer { busy = false }
        let cache = cache
        result = await Task.detached(priority: .utility) {
            URLCache.shared.removeAllCachedResponses()
            do {
                try cache.clear(includeDownloads: choice == .all)
                return hubText("清理完成")
            } catch { return hubText("部分缓存无法清理") }
        }.value
        GameArtwork.clearCache()
        await scan()
    }
}

private struct LabeledCacheSize: View {
    @Environment(\.locale) private var locale
    let title: LocalizedStringKey
    let bytes: Int64

    var body: some View {
        HStack {
            Text(title)
            Spacer()
            Text(bytes.formatted(.byteCount(style: .file, spellsOutZero: false).locale(locale)))
                .foregroundColor(HubTheme.secondary)
        }
    }
}

struct HubLicensesView: View {
    private struct LicenseEntry: Identifiable, Sendable {
        let id: String
        let url: URL
        let displayName: String
        let license: String?
    }

    private struct LicenseMetadata {
        let fileName: String
        let displayName: String
        let license: String
    }

    private static let knownMetadata: [LicenseMetadata] = [
        .init(fileName: "AliceHub", displayName: "AliceHub", license: "GPL-2.0"),
        .init(fileName: "xsystem4", displayName: "xsystem4", license: "GPL-2.0"),
        .init(fileName: "libsys4", displayName: "libsys4", license: "GPL-2.0"),
        .init(fileName: "xsystem35", displayName: "xsystem35", license: "GPL-2.0"),
        .init(fileName: "system3-sdl2", displayName: "system3-sdl2", license: "GPL-2.0"),
        .init(fileName: "SDL", displayName: "SDL2", license: "zlib"),
        .init(fileName: "SDL2_mixer", displayName: "SDL2_mixer", license: "zlib"),
        .init(fileName: "SDL2_ttf", displayName: "SDL2_ttf", license: "zlib"),
        .init(fileName: "ymfm", displayName: "ymfm", license: "BSD-3-Clause"),
        .init(fileName: "dr_mp3", displayName: "dr_mp3", license: "MIT-0 / PD"),
        .init(fileName: "stb_vorbis", displayName: "stb_vorbis", license: "MIT / PD"),
        .init(fileName: "minimp3", displayName: "minimp3", license: "CC0-1.0"),
        .init(fileName: "TinySoundFont", displayName: "TinySoundFont", license: "MIT"),
        .init(fileName: "TimGM6mb", displayName: "TimGM6mb SoundFont", license: "GPL-2.0"),
        .init(fileName: "cglm", displayName: "cglm", license: "MIT"),
        .init(fileName: "freetype", displayName: "FreeType", license: "FTL / GPL-2.0"),
        .init(fileName: "libarchive", displayName: "libarchive", license: "BSD-2-Clause"),
        .init(fileName: "mbedtls", displayName: "mbedTLS", license: "Apache-2.0"),
        .init(fileName: "libsmb2", displayName: "libsmb2", license: "LGPL-2.1"),
        .init(fileName: "libnfs", displayName: "libnfs", license: "LGPL-2.1"),
        .init(fileName: "libssh2", displayName: "libssh2", license: "BSD-3-Clause"),
        .init(fileName: "xz", displayName: "XZ Utils (liblzma)", license: "0BSD"),
        .init(fileName: "zlib", displayName: "zlib", license: "zlib"),
        .init(fileName: "libdeflate", displayName: "libdeflate", license: "MIT"),
        .init(fileName: "libffi", displayName: "libffi", license: "MIT"),
        .init(fileName: "libjpeg-turbo", displayName: "libjpeg-turbo", license: "IJG / BSD-3 / zlib"),
        .init(fileName: "libogg", displayName: "libogg", license: "BSD-3-Clause"),
        .init(fileName: "libopus", displayName: "libopus", license: "BSD-3-Clause"),
        .init(fileName: "libpng", displayName: "libpng", license: "libpng"),
        .init(fileName: "libsndfile", displayName: "libsndfile", license: "LGPL-2.1"),
        .init(fileName: "libvorbis", displayName: "libvorbis", license: "BSD-3-Clause"),
        .init(fileName: "libwebp", displayName: "libwebp", license: "BSD-3-Clause"),
        .init(fileName: "cJSON", displayName: "cJSON", license: "MIT"),
        .init(fileName: "pl_mpeg", displayName: "PL_MPEG", license: "MIT"),
        .init(fileName: "sts_mixer", displayName: "sts_mixer", license: "Unlicense"),
        .init(fileName: "kvec", displayName: "kvec (klib)", license: "MIT"),
        .init(fileName: "GARbro", displayName: "GARbro (AFAv3)", license: "MIT"),
        .init(fileName: "MT19937", displayName: "MT19937", license: "LGPL-2.0+"),
        .init(fileName: "base64", displayName: "wpa_supplicant Base64", license: "BSD-3-Clause"),
        .init(fileName: "bsd-queue", displayName: "BSD sys/queue.h", license: "BSD-3-Clause"),
        .init(fileName: "nanojpeg", displayName: "NanoJPEG", license: "MIT"),
        .init(fileName: "microui", displayName: "microui", license: "MIT"),
        .init(fileName: "VL-Gothic-Regular", displayName: "VL Gothic Regular", license: "BSD / M+"),
        .init(fileName: "HanaMinA", displayName: "Hanazono Mincho A", license: "Hanazono / OFL"),
        .init(fileName: "MTLc3m", displayName: "MTLc3m", license: "Apache-2.0"),
        .init(fileName: "mincho", displayName: "IPAex Mincho", license: "IPA Font v1.0"),
    ]

    private let licenses = Bundle.main.resourceURL?
        .appendingPathComponent("licenses", isDirectory: true)
    @State private var entries: [LicenseEntry]?

    private static func loadEntries(in licenses: URL?) -> [LicenseEntry] {
        guard let licenses else { return [] }
        let urls = (try? FileManager.default.contentsOfDirectory(at: licenses, includingPropertiesForKeys: nil, options: .skipsHiddenFiles)) ?? []
        let byName = Dictionary(uniqueKeysWithValues: urls.map { ($0.lastPathComponent, $0) })
        var result: [LicenseEntry] = []
        var seen = Set<String>()
        for meta in Self.knownMetadata {
            if let url = byName[meta.fileName] {
                result.append(LicenseEntry(id: meta.fileName, url: url, displayName: meta.displayName, license: meta.license))
                seen.insert(meta.fileName)
            }
        }
        let extras = urls.filter { !seen.contains($0.lastPathComponent) }
            .sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }
        for url in extras {
            let name = url.lastPathComponent
            result.append(LicenseEntry(id: name, url: url, displayName: name, license: nil))
        }
        return result
    }

    var body: some View {
        List {
            if let entries {
                if entries.isEmpty { Text("没有许可证") }
                ForEach(entries) { entry in
                    NavigationLink {
                        HubToolFileTextView(title: entry.displayName, url: entry.url)
                    } label: {
                        HStack(spacing: 8) {
                            Text(entry.displayName).foregroundColor(HubTheme.text)
                            Spacer(minLength: 8)
                            if let license = entry.license {
                                Text(license).font(.caption).foregroundColor(HubTheme.secondary)
                            }
                        }
                    }
                }
            } else {
                ProgressView()
            }
        }.listRowBackground(HubTheme.surface)
            .listStyle(.inset).modifier(HubListStyle())
            .navigationTitle(hubText("开源许可证"))
            .task {
                guard entries == nil else { return }
                let directory = licenses
                entries = await Task.detached(priority: .utility) {
                    Self.loadEntries(in: directory)
                }.value
            }
    }
}

struct HubErrorReportView: View {
    var message: String? = nil
    @State private var logs: [Log] = []

    private struct Log: Identifiable {
        let id: String
        let text: String
    }

    var body: some View {
        List {
            if let message {
                Section("错误") {
                    Text(message).textSelection(.enabled)
                    ReportShareButton(text: report(message))
                }.listRowBackground(HubTheme.surface)
            }
            Section("日志") {
                if logs.isEmpty { Text("暂无日志") }
                ForEach(logs) { log in
                    NavigationLink {
                        HubToolTextView(title: log.id, text: log.text, share: report(log.text))
                    } label: {
                        Text(log.id)
                    }
                }
            }.listRowBackground(HubTheme.surface)
        }.listStyle(.inset).modifier(HubListStyle())
            .navigationTitle(hubText("错误报告"))
            .task {
                let directory = MacPaths.root
                    .appendingPathComponent("Logs", isDirectory: true)
                logs = await Task.detached(priority: .utility) {
                    let files = FileManager.default.enumerator(at: directory, includingPropertiesForKeys: [.isRegularFileKey, .isSymbolicLinkKey], options: [.skipsHiddenFiles])
                    return (files?.allObjects as? [URL] ?? []).compactMap { url -> (String, URL)? in
                        guard ["log", "txt"].contains(url.pathExtension.lowercased()),
                              let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey]),
                              values.isRegularFile == true, values.isSymbolicLink != true,
                              let rel = HubToolFiles.relativePath(of: url, in: directory) else { return nil }
                        return (rel, url)
                    }.sorted { $0.0 < $1.0 }.compactMap { rel, url in
                        HubToolFiles.logTail(url).map { Log(id: rel, text: $0) }
                    }
                }.value
            }
    }

    private func report(_ text: String) -> String {
        let version = UpdateCheck.currentVersionLabel
        var header = "AliceHub \(version) · macOS \(ProcessInfo.processInfo.operatingSystemVersionString)"
#if os(macOS)
#if arch(arm64)
        let arch = "arm64"
#elseif arch(x86_64)
        let arch = "x86_64"
#else
        let arch = "unknown"
#endif
        var translated: Int32 = 0
        var size = MemoryLayout<Int32>.size
        let isRosetta = sysctlbyname("sysctl.proc_translated", &translated, &size, nil, 0) == 0 && translated == 1
        header += " · \(arch)\(isRosetta ? " (Rosetta 2)" : "")"
#endif
        return "\(header)\n\n\(text)"
    }
}

private struct HubToolFileTextView: View {
    let title: String
    let url: URL
    @State private var text: String?

    var body: some View {
        Group {
            if let text {
                HubToolTextView(title: title, text: text)
            } else {
                ProgressView()
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .background(HubTheme.background.ignoresSafeArea())
                    .navigationTitle(title)
            }
        }
        .task(id: url) {
            let fileURL = url
            text = await Task.detached(priority: .utility) {
                (try? String(contentsOf: fileURL, encoding: .utf8)) ?? hubText("无法读取文件")
            }.value
        }
    }
}

private struct HubToolTextView: View {
    let title: String
    let text: String
    var share: String? = nil

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 16) {
                if let share { ReportShareButton(text: share) }
                Text(text).font(.system(.body, design: .monospaced)).textSelection(.enabled)
                    .frame(maxWidth: .infinity, alignment: .leading).modifier(HubCard())
            }.padding(20)
        }.background(HubTheme.background.ignoresSafeArea())
            .navigationTitle(title)
    }
}

private struct ReportShareButton: View {
    let text: String
    @State private var sharing = false

    var body: some View {
        Button { sharing = true } label: {
            Label("分享报告", systemImage: "square.and.arrow.up")
        }.buttonStyle(.borderedProminent)
            .sheet(isPresented: $sharing) { ReportShareSheet(text: text) }
    }
}

private struct ReportShareSheet: View {
    let text: String
    @Environment(\.dismiss) private var dismiss
    var body: some View { VStack { TextEditor(text: .constant(text)).frame(minWidth: 600, minHeight: 300); Button(macLocalized("拷貝報告")) { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(text, forType: .string) }; Button("完成") { dismiss() } }.padding() }
}

struct HubManualView: View {
    @Environment(\.dismiss) private var dismiss
    @StateObject private var browser: ManualBrowser
    private let onDismiss: (() -> Void)?

    init(manual: HubToolFiles.Manual, onDismiss: (() -> Void)? = nil) {
        _browser = StateObject(wrappedValue: ManualBrowser(manual: manual))
        self.onDismiss = onDismiss
    }

    var body: some View {
        NavigationStack {
            ManualWebView(webView: browser.webView)
                .overlay {
                    if browser.failed {
                        Text("无法打开游戏说明书").padding(20).modifier(HubCard()).allowsHitTesting(false)
                    }
                }
                .navigationTitle(hubText("游戏说明书"))
                .toolbar {
                    ToolbarItem(placement: .navigation) {
                        Button { browser.goBack() } label: { Label("上一页", systemImage: "chevron.backward") }
                            .disabled(!browser.canGoBack)
                    }
                    ToolbarItem(placement: .confirmationAction) {
                        Button("完成") {
                            if let onDismiss { onDismiss() } else { dismiss() }
                        }
                    }
                }
                .task { await browser.load() }
        }.modifier(MacSheetSize()).modifier(HubAppearanceModifier())
    }
}

private struct ManualWebView: NSViewRepresentable {
    let webView: WKWebView

    func makeNSView(context: Context) -> WKWebView { webView }
    func updateNSView(_ webView: WKWebView, context: Context) {}
}

@MainActor
private final class ManualBrowser: NSObject, ObservableObject, WKNavigationDelegate {
    let webView: WKWebView
    @Published private(set) var canGoBack = false
    @Published private(set) var failed = false
    private let manual: HubToolFiles.Manual
    private var history: NSKeyValueObservation?
    private var loaded = false

    init(manual: HubToolFiles.Manual) {
        self.manual = manual
        let configuration = WKWebViewConfiguration()
        configuration.defaultWebpagePreferences.allowsContentJavaScript = false
        configuration.websiteDataStore = .nonPersistent()
        webView = WKWebView(frame: .zero, configuration: configuration)
        super.init()
        webView.navigationDelegate = self
        history = webView.observe(\.canGoBack, options: .new) { [weak self] _, change in
            guard let value = change.newValue else { return }
            Task { @MainActor in self?.canGoBack = value }
        }
    }

    func load() async {
        guard !loaded else { return }
        do {
            let rules = try await WKContentRuleListStore.default().compileContentRuleList(
                forIdentifier: "AliceHubOfflineManual",
                encodedContentRuleList: HubToolFiles.Manual.resourceRules
            )
            guard !Task.isCancelled, !loaded else { return }
            guard let rules else { failed = true; return }
            webView.configuration.userContentController.add(rules)
            loaded = true
            webView.loadFileURL(manual.index, allowingReadAccessTo: manual.root)
        } catch {
            if !Task.isCancelled { failed = true }
        }
    }

    func goBack() {
        if webView.canGoBack { webView.goBack() }
    }

    func webView(_ webView: WKWebView, decidePolicyFor action: WKNavigationAction, decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        guard action.targetFrame != nil, let url = action.request.url, manual.canNavigate(to: url) else {
            decisionHandler(.cancel)
            return
        }
        decisionHandler(.allow)
    }

    func webView(_ webView: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: Error) {
        if (error as NSError).code != NSURLErrorCancelled { failed = true }
    }

    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        failed = false
    }
}
