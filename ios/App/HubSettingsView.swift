import SwiftUI
import UniformTypeIdentifiers

struct HubSettingsView: View {
    let games: URL
    @Environment(\.dismiss) private var dismiss
    @HubLocalizedText private var localized
    @AppStorage(HubAppearance.storageKey) private var appearance = HubAppearance.system.rawValue
    @AppStorage(HubPalette.storageKey) private var palette = HubPalette.indigo.rawValue
    @AppStorage(HubPalette.customHexKey) private var customPaletteHex = HubPalette.defaultCustomHex
    @AppStorage(HubLanguage.storageKey) private var language = HubLanguage.system.rawValue
    @AppStorage(LibraryHomeFilter.storageKey) private var defaultHomeFilterRaw = LibraryHomeFilter.all.rawValue
    @AppStorage(DownloadConcurrency.storageKey) private var downloadConcurrency = DownloadConcurrency.defaultValue
    @AppStorage("hub.longPressCtrl") private var longPressCtrl = false
    @AppStorage(OnlineInstall.storageKey) private var onlineInstall = false
    @AppStorage(UpdateCheck.storageKey) private var checkForUpdates = true
    @State private var onlineDisclaimer = false
    @State private var gamepad = false
    @State private var showingCustomPalette = false
    @State private var pendingCustomPaletteHex: String? = nil
    @State private var choosingSyncFolder = false
    @State private var importingAllSaves = false
    @State private var confirmImportAllSaves = false
    @State private var exportedSavesArchive: ExportedSavesArchive?
    @State private var pendingExportedArchiveURL: URL?
    @State private var syncFolder: String? = nil
    @State private var syncing = false
    @State private var syncMessage: String?
    @State private var clearingCache = false
    @State private var checkingUpdate = false
    @State private var manualUpdateRelease: UpdateCheck.ReleaseInfo?
    @State private var updateStatusMessage: String?

    private var clampedConcurrency: Binding<Int> {
        Binding(
            get: { DownloadConcurrency.clamped(downloadConcurrency) },
            set: { downloadConcurrency = DownloadConcurrency.clamped($0) }
        )
    }

    private var appearanceBinding: Binding<String> {
        Binding(
            get: { appearance },
            set: { nextRaw in
                guard nextRaw != appearance else { return }
                let next = HubAppearance(rawValue: nextRaw) ?? .system
                HubAppearanceTransition.transition(to: next) {
                    appearance = next.rawValue
                }
            }
        )
    }

    private var activePalette: HubPalette {
        HubPalette(rawValue: palette) ?? .indigo
    }

    private var paletteSummary: String {
        if activePalette == .custom {
            let hex = HubPalette.parseHex(customPaletteHex).map(HubPalette.formatHex) ?? HubPalette.defaultCustomHex
            return "\(hubText(activePalette.title)) \(hex)"
        }
        return hubText(activePalette.title)
    }

    private func selectPresetPalette(_ next: HubPalette) {
        if next == .custom {
            showingCustomPalette = true
            return
        }
        guard next.rawValue != palette else { return }
        HubAppearanceTransition.transitionPalette {
            palette = next.rawValue
        }
    }

    private func applyCustomPalette(hex: String) {
        let normalized = HubPalette.parseHex(hex).map(HubPalette.formatHex) ?? HubPalette.defaultCustomHex
        guard palette != HubPalette.custom.rawValue || customPaletteHex != normalized else { return }
        HubAppearanceTransition.transitionPalette {
            customPaletteHex = normalized
            palette = HubPalette.custom.rawValue
        }
    }

    private func checkUpdateNow() {
        guard !checkingUpdate else { return }
        checkingUpdate = true
        Task { @MainActor in
            let result = await UpdateCheck.checkForUpdate()
            checkingUpdate = false
            switch result {
            case .updateAvailable(let release):
                manualUpdateRelease = release
            case .upToDate:
                updateStatusMessage = localized("当前已是最新版本（%@）。", UpdateCheck.currentVersionLabel)
            case .failed:
                updateStatusMessage = localized("无法连接到更新服务器，请检查网络后重试。")
            }
        }
    }

    private func applyPendingCustomPalette() {
        guard let hex = pendingCustomPaletteHex else { return }
        pendingCustomPaletteHex = nil
        applyCustomPalette(hex: hex)
    }

    var body: some View {
        NavigationView {
            List {
                Section("语言") {
                    Picker("应用语言", selection: $language) {
                        ForEach(HubLanguage.allCases) { Text(LocalizedStringKey($0.title)).tag($0.rawValue) }
                    }
                }.listRowBackground(HubTheme.surface)
                Section("下载") {
                    Toggle("检查更新", isOn: $checkForUpdates)
                    Button { checkUpdateNow() } label: {
                        HStack {
                            Text("立即检查更新").foregroundColor(HubTheme.text)
                            Spacer()
                            if checkingUpdate {
                                ProgressView()
                            } else {
                                Text(UpdateCheck.currentVersionLabel)
                                    .foregroundColor(HubTheme.secondary)
                            }
                        }.contentShape(Rectangle())
                    }.buttonStyle(.plain).disabled(checkingUpdate)
                    Toggle("在线安装", isOn: Binding(
                        get: { onlineInstall },
                        set: { enabled in if enabled { onlineDisclaimer = true } else { onlineInstall = false } }
                    ))
                    Stepper(value: clampedConcurrency, in: DownloadConcurrency.range) {
                        HStack {
                            Text("并发下载数")
                            Spacer()
                            Text("\(DownloadConcurrency.clamped(downloadConcurrency))")
                                .foregroundColor(.secondary)
                        }
                    }
                }.listRowBackground(HubTheme.surface)
                Section("外观") {
                    Picker("主题模式", selection: appearanceBinding) {
                        ForEach(HubAppearance.allCases) { Text(LocalizedStringKey($0.title)).tag($0.rawValue) }
                    }.pickerStyle(.segmented).padding(.vertical, 8)
                    Button { showingCustomPalette = true } label: {
                        HStack(spacing: 14) {
                            Image(systemName: "paintpalette").font(.system(size: 18, weight: .medium))
                                .foregroundColor(HubTheme.primary)
                                .frame(width: 42, height: 42).background(HubTheme.variant)
                                .clipShape(RoundedRectangle(cornerRadius: 12))
                            Text("主题配色").font(.body.weight(.semibold)).foregroundColor(HubTheme.text)
                            Spacer(minLength: 8)
                            Text(paletteSummary)
                                .font(.caption.weight(.medium))
                                .foregroundColor(HubTheme.primaryChip)
                                .padding(.horizontal, 9).padding(.vertical, 5)
                                .background(HubTheme.primaryChipBackground)
                                .clipShape(Capsule())
                            Image(systemName: "chevron.right").font(.caption.weight(.semibold)).foregroundColor(HubTheme.secondary)
                        }.padding(.vertical, 4).contentShape(Rectangle())
                    }.buttonStyle(.plain)
                    HubPaletteStrip(
                        active: activePalette,
                        customHex: customPaletteHex,
                        onSelect: selectPresetPalette
                    ).padding(.vertical, 6)
                    Picker("默认主页", selection: Binding(
                        get: { LibraryHomeFilter.resolve(defaultHomeFilterRaw) },
                        set: { defaultHomeFilterRaw = $0.rawValue }
                    )) {
                        ForEach(LibraryHomeFilter.allCases) { filter in
                            Text(localized(filter.title)).tag(filter)
                        }
                    }
                }.listRowBackground(HubTheme.surface)
                Section("操作") {
                    NavigationLink { TouchControlsGuideView(initialEngine: .system35) } label: {
                        HubActionLabel(title: "触屏操作说明", symbol: "hand.tap", navigates: false)
                    }
                    Button { gamepad = true } label: {
                        HubActionLabel(title: "手柄设置", symbol: "gamecontroller")
                    }.buttonStyle(.plain)
                    Toggle(padText("Long Press to Skip (Hold Ctrl)"), isOn: $longPressCtrl)
                }.listRowBackground(HubTheme.surface)
                Section {
                    if let syncFolder {
                        HubActionLabel(title: localized("同步文件夹：%@", syncFolder), symbol: "icloud", navigates: false)
                        Button { syncNow() } label: {
                            HubActionLabel(title: syncing ? "正在同步…" : "立即同步全部存档", symbol: "arrow.triangle.2.circlepath", navigates: false)
                        }.buttonStyle(.plain).disabled(syncing)
                        Button { choosingSyncFolder = true } label: {
                            HubActionLabel(title: "更换同步文件夹", symbol: "folder")
                        }.buttonStyle(.plain).disabled(syncing)
                        Button {
                            syncing = true
                            SaveSyncFolder.enqueue {
                                SaveSyncFolder.clear()
                                DispatchQueue.main.async {
                                    self.syncFolder = nil
                                    syncing = false
                                }
                            }
                        } label: {
                            HubActionLabel(title: "停用存档同步", symbol: "icloud.slash", destructive: true, navigates: false)
                        }.buttonStyle(.plain).disabled(syncing)
                    } else {
                        Button { choosingSyncFolder = true } label: {
                            HubActionLabel(title: "选择同步文件夹", symbol: "icloud")
                        }.buttonStyle(.plain).disabled(syncing)
                    }
                    Button { exportAllSaves() } label: {
                        HubActionLabel(title: "导出全部存档 (ZIP)", symbol: "square.and.arrow.up", navigates: false)
                    }.buttonStyle(.plain).disabled(syncing)
                    Button { confirmImportAllSaves = true } label: {
                        HubActionLabel(title: "导入全部存档 (ZIP)", symbol: "square.and.arrow.down", navigates: false)
                    }.buttonStyle(.plain).disabled(syncing)
                } header: {
                    Text("存档同步")
                } footer: {
                    Text("在“文件”中进入或新建一个子文件夹后再点“打开”（不可直接选根目录）。启动游戏前双向同步；手动同步、切到后台和退出游戏时只上传。两边都有不同修改时保留两份，覆盖本机存档前会自动备份。若因 LiveContainer 或签名限制无法选文件夹，请开启 Fix File Picker、改用个人账号直接自签，或使用上方 ZIP 导出/导入与“文件 → 我的 iPhone → AliceHub → Saves”。")
                }.listRowBackground(HubTheme.surface)
                Section("工具") {
                    NavigationLink { HubCacheView(games: games, busy: $clearingCache) } label: {
                        HubActionLabel(title: "清理缓存", symbol: "trash", navigates: false)
                    }
                    NavigationLink { HubErrorReportView() } label: {
                        HubActionLabel(title: "错误报告", symbol: "exclamationmark.bubble", navigates: false)
                    }
                }.listRowBackground(HubTheme.surface)
                Section("关于") {
                    Link(destination: URL(string: "https://t.me/alicehub_xyz")!) {
                        HubActionLabel(title: "Telegram", symbol: "paperplane")
                    }
                    Link(destination: URL(string: "https://discord.gg/YfSPQUaAZB")!) {
                        HubActionLabel(title: "Discord", symbol: "bubble.left.and.bubble.right")
                    }
                    NavigationLink { HubLicensesView() } label: {
                        HubActionLabel(title: "开源许可证", symbol: "doc.text", navigates: false)
                    }
                    Link(destination: URL(string: "https://github.com/TomorrowX6/AliceHub")!) {
                        HubActionLabel(title: "AliceHub", symbol: "curlybraces")
                    }
                }.listRowBackground(HubTheme.surface)
            }
            .listStyle(.insetGrouped).modifier(HubListStyle())
            .navigationTitle(localized("设置")).navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("完成") { dismiss() }.disabled(clearingCache || syncing) } }
            .fileImporter(isPresented: $importingAllSaves, allowedContentTypes: [.zip], allowsMultipleSelection: false) { result in
                switch result {
                case .success(let urls):
                    guard let url = urls.first else { return }
                    importAllSaves(from: url)
                case .failure(let error):
                    syncMessage = error.localizedDescription
                }
            }
        }.navigationViewStyle(.stack).modifier(HubAppearanceModifier())
            .interactiveDismissDisabled(clearingCache || syncing)
            .sheet(isPresented: $gamepad) { GamepadEditor(game: nil).modifier(HubAppearanceModifier()) }
            .sheet(item: $manualUpdateRelease) { release in
                HubUpdateSheet(release: release).modifier(HubAppearanceModifier())
            }
            .alert("检查更新", isPresented: Binding(get: { updateStatusMessage != nil }, set: { if !$0 { updateStatusMessage = nil } })) {
                Button("好", role: .cancel) {}
            } message: {
                Text(updateStatusMessage ?? "")
            }
            .sheet(isPresented: $showingCustomPalette, onDismiss: applyPendingCustomPalette) {
                HubCustomPaletteSheet(
                    initialHex: activePalette == .custom
                        ? customPaletteHex
                        : HubPalette.formatHex(activePalette.tokens(isDark: false, customHex: customPaletteHex).primary)
                ) { pickedHex in
                    pendingCustomPaletteHex = pickedHex
                }.modifier(HubAppearanceModifier())
            }
            .fileImporter(isPresented: $choosingSyncFolder, allowedContentTypes: [.folder], allowsMultipleSelection: false) { result in
                switch result {
                case .success(let urls):
                    guard let url = urls.first else { return }
                    syncNow(picking: url)
                case .failure(let error):
                    syncMessage = error.localizedDescription
                }
            }
            .sheet(item: $exportedSavesArchive, onDismiss: cleanupExportedArchive) { archive in
                SaveArchiveExporter(url: archive.url) {
                    exportedSavesArchive = nil
                }
            }
            .alert("导入全部存档 (ZIP)", isPresented: $confirmImportAllSaves) {
                Button("取消", role: .cancel) {}
                Button("继续导入") {
                    DispatchQueue.main.async { importingAllSaves = true }
                }
            } message: {
                Text("将从 ZIP 压缩包恢复多款游戏的存档。覆盖已存在的游戏存档前会自动备份。")
            }
            .alert("免责声明与使用条款", isPresented: $onlineDisclaimer) {
                Button("取消", role: .cancel) {}
                Button("已阅读并同意") { onlineInstall = true }
            } message: { Text(LocalizedStringKey(OnlineInstall.disclaimer)) }
            .alert("存档同步", isPresented: Binding(get: { syncMessage != nil }, set: { if !$0 { syncMessage = nil } })) {
                Button("好", role: .cancel) { syncMessage = nil }
            } message: { Text(syncMessage ?? "") }
            .task {
                guard SaveSyncFolder.isConfigured else { syncFolder = nil; return }
                let name = await Task.detached(priority: .userInitiated) { SaveSyncFolder.displayName }.value
                if !Task.isCancelled { syncFolder = name }
            }
    }

    private func syncNow(picking folder: URL? = nil) {
        let capturedBookmark: Data?
        if let folder {
            do {
                capturedBookmark = try SaveSyncFolder.captureBookmark(for: folder)
            } catch {
                syncMessage = error.localizedDescription
                return
            }
        } else {
            capturedBookmark = nil
        }
        syncing = true
        SaveSyncFolder.enqueue {
            let message: String
            do {
                let summary: SaveSync.Summary?
                if let capturedBookmark {
                    summary = try SaveSyncFolder.replaceAndSyncAll(withBookmark: capturedBookmark)
                } else {
                    summary = try SaveSyncFolder.syncAll()
                }
                message = summary.map {
                    hubText("同步完成：上传 %lld 个文件。", $0.pushed)
                        + ($0.conflicts > 0 ? "\n" + hubText("%lld 个文件两边都有不同修改，已保持不变。", $0.conflicts) : "")
                        + ($0.skipped > 0 ? "\n" + hubText("%lld 个文件正在修改，已跳过。", $0.skipped) : "")
                } ?? hubText("尚未选择同步文件夹。")
            } catch { message = error.localizedDescription }
            let name = SaveSyncFolder.displayName
            DispatchQueue.main.async {
                syncFolder = name
                syncing = false
                syncMessage = message
            }
        }
    }

    private func exportAllSaves() {
        syncing = true
        SaveSyncFolder.enqueue {
            do {
                let summary = try SaveSyncFolder.exportAllSavesZip()
                guard let url = summary.url else { throw SaveSync.Failure.noSavesToExport }
                DispatchQueue.main.async {
                    syncing = false
                    pendingExportedArchiveURL = url
                    exportedSavesArchive = ExportedSavesArchive(url: url)
                }
            } catch {
                DispatchQueue.main.async {
                    syncing = false
                    syncMessage = error.localizedDescription
                }
            }
        }
    }

    private func importAllSaves(from url: URL) {
        syncing = true
        let access = url.startAccessingSecurityScopedResource()
        SaveSyncFolder.enqueue {
            defer { if access { url.stopAccessingSecurityScopedResource() } }
            let message: String
            do {
                let summary = try SaveSyncFolder.importAllSavesZip(from: url)
                message = hubText("已导入 %lld 款游戏的 %lld 个存档文件。", summary.gameCount, summary.fileCount)
            } catch {
                message = error.localizedDescription
            }
            DispatchQueue.main.async {
                syncing = false
                syncMessage = message
            }
        }
    }

    private func cleanupExportedArchive() {
        if let url = pendingExportedArchiveURL {
            try? FileManager.default.removeItem(at: url)
            pendingExportedArchiveURL = nil
        }
    }
}

private struct HubPaletteStrip: View {
    @Environment(\.colorScheme) private var colorScheme
    let active: HubPalette
    let customHex: String
    let onSelect: (HubPalette) -> Void

    var body: some View {
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 12) {
                ForEach(HubPalette.allCases) { item in
                    let selected = item == active
                    let tokens = item.tokens(isDark: colorScheme == .dark, customHex: customHex)
                    Button { onSelect(item) } label: {
                        VStack(spacing: 6) {
                            HubTriToneSwatch(tokens: tokens, selected: selected, size: 44)
                            Text(LocalizedStringKey(item.shortTitle))
                                .font(.caption2.weight(selected ? .bold : .regular))
                                .foregroundColor(selected ? HubTheme.primary : HubTheme.secondary)
                                .lineLimit(1)
                        }.frame(width: 54)
                    }.buttonStyle(.plain)
                }
            }.padding(.horizontal, 2)
        }
    }
}

private struct HubTriToneSwatch: View {
    let tokens: HubPaletteTokens
    let selected: Bool
    let size: CGFloat

    var body: some View {
        ZStack {
            if selected {
                Circle()
                    .stroke(Color(tokens.primary), lineWidth: 2.2)
                    .frame(width: size, height: size)
            }
            let inner = size - 9
            Canvas { ctx, canvasSize in
                let center = CGPoint(x: canvasSize.width / 2, y: canvasSize.height / 2)
                let radius = min(canvasSize.width, canvasSize.height) / 2

                var top = Path()
                top.move(to: center)
                top.addArc(center: center, radius: radius, startAngle: .degrees(180), endAngle: .degrees(360), clockwise: false)
                top.closeSubpath()
                ctx.fill(top, with: .color(Color(tokens.primary)))

                var bottomLeft = Path()
                bottomLeft.move(to: center)
                bottomLeft.addArc(center: center, radius: radius, startAngle: .degrees(90), endAngle: .degrees(180), clockwise: false)
                bottomLeft.closeSubpath()
                ctx.fill(bottomLeft, with: .color(Color(tokens.primaryChipBackground)))

                var bottomRight = Path()
                bottomRight.move(to: center)
                bottomRight.addArc(center: center, radius: radius, startAngle: .degrees(0), endAngle: .degrees(90), clockwise: false)
                bottomRight.closeSubpath()
                ctx.fill(bottomRight, with: .color(Color(tokens.background)))
            }
            .frame(width: inner, height: inner)
            .clipShape(Circle())
            .overlay(Circle().stroke(Color.primary.opacity(0.14), lineWidth: 1))

            if selected {
                Circle()
                    .fill(Color(tokens.primary))
                    .frame(width: inner * 0.48, height: inner * 0.48)
                Image(systemName: "checkmark")
                    .font(.system(size: max(9, inner * 0.24), weight: .bold))
                    .foregroundColor(Color(tokens.onPrimary))
            }
        }
        .frame(width: size, height: size)
    }
}

private struct HubCustomPaletteSheet: View {
    private static let quickSeeds: [String] = [
        "#D84374", "#C62828", "#E65100", "#B87300",
        "#2E7D32", "#00838F", "#1565C0", "#7B1FA2"
    ]

    @Environment(\.dismiss) private var dismiss
    @Environment(\.colorScheme) private var colorScheme
    @State private var pickedColor: Color
    @State private var hexText: String
    let onApply: (String) -> Void

    init(initialHex: String, onApply: @escaping (String) -> Void) {
        let validHex = HubPalette.parseHex(initialHex).map(HubPalette.formatHex) ?? HubPalette.defaultCustomHex
        let initialUIColor = HubPalette.parseHex(validHex) ?? HubPalette.rgb(0xD84374)
        _pickedColor = State(initialValue: Color(initialUIColor))
        _hexText = State(initialValue: validHex)
        self.onApply = onApply
    }

    private var currentHex: String {
        HubPalette.parseHex(hexText).map(HubPalette.formatHex) ?? HubPalette.formatHex(UIColor(pickedColor))
    }

    private var previewTokens: HubPaletteTokens {
        HubPalette.custom.tokens(isDark: colorScheme == .dark, customHex: currentHex)
    }

    var body: some View {
        NavigationView {
            List {
                Section {
                    HStack(spacing: 14) {
                        HubTriToneSwatch(tokens: previewTokens, selected: true, size: 54)
                        VStack(alignment: .leading, spacing: 6) {
                            Text(currentHex)
                                .font(.system(.headline, design: .monospaced))
                                .foregroundColor(HubTheme.text)
                            HStack(spacing: 6) {
                                Text("主色")
                                    .font(.caption2.weight(.bold))
                                    .foregroundColor(Color(previewTokens.onPrimary))
                                    .padding(.horizontal, 8).padding(.vertical, 3)
                                    .background(Color(previewTokens.primary))
                                    .clipShape(Capsule())
                                Text("容器")
                                    .font(.caption2.weight(.bold))
                                    .foregroundColor(Color(previewTokens.primaryChip))
                                    .padding(.horizontal, 8).padding(.vertical, 3)
                                    .background(Color(previewTokens.primaryChipBackground))
                                    .clipShape(Capsule())
                                Text("背景")
                                    .font(.caption2.weight(.bold))
                                    .foregroundColor(HubTheme.secondary)
                                    .padding(.horizontal, 8).padding(.vertical, 3)
                                    .background(Color(previewTokens.surface))
                                    .overlay(Capsule().stroke(Color.primary.opacity(0.14), lineWidth: 1))
                                    .clipShape(Capsule())
                            }
                        }
                        Spacer(minLength: 0)
                    }
                    .padding(.vertical, 6)
                }
                .listRowBackground(Color(previewTokens.background))

                Section("调色盘") {
                    ColorPicker("选择颜色", selection: Binding(
                        get: { pickedColor },
                        set: { next in
                            pickedColor = next
                            hexText = HubPalette.formatHex(UIColor(next))
                        }
                    ), supportsOpacity: false)
                    HStack {
                        Text("十六进制色值").foregroundColor(HubTheme.secondary)
                        Spacer()
                        TextField("#D84374", text: $hexText)
                            .multilineTextAlignment(.trailing)
                            .font(.system(.body, design: .monospaced))
                            .textInputAutocapitalization(.characters)
                            .disableAutocorrection(true)
                            .onChange(of: hexText) { next in
                                if let parsed = HubPalette.parseHex(next) {
                                    pickedColor = Color(parsed)
                                }
                            }
                    }
                    ScrollView(.horizontal, showsIndicators: false) {
                        HStack(spacing: 10) {
                            ForEach(Self.quickSeeds, id: \.self) { seed in
                                let uiColor = HubPalette.parseHex(seed) ?? .systemPink
                                Button {
                                    pickedColor = Color(uiColor)
                                    hexText = seed
                                } label: {
                                    Circle()
                                        .fill(Color(uiColor))
                                        .frame(width: 30, height: 30)
                                        .overlay(
                                            Circle().stroke(
                                                currentHex == seed ? Color.primary : Color.primary.opacity(0.18),
                                                lineWidth: currentHex == seed ? 2.5 : 1
                                            )
                                        )
                                }.buttonStyle(.plain)
                            }
                        }.padding(.vertical, 6)
                    }
                }.listRowBackground(HubTheme.surface)
            }
            .listStyle(.insetGrouped).modifier(HubListStyle())
            .navigationTitle("自定义调色板").navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("取消") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("应用") {
                        onApply(currentHex)
                        dismiss()
                    }
                }
            }
        }.navigationViewStyle(.stack)
    }
}

private struct ExportedSavesArchive: Identifiable {
    let id = UUID()
    let url: URL
}

private struct SaveArchiveExporter: UIViewControllerRepresentable {
    let url: URL
    let done: () -> Void
    func makeCoordinator() -> Coordinator { Coordinator(url: url, done: done) }
    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker = UIDocumentPickerViewController(forExporting: [url], asCopy: true)
        picker.delegate = context.coordinator
        return picker
    }
    func updateUIViewController(_ controller: UIDocumentPickerViewController, context: Context) {}
    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        let url: URL
        let done: () -> Void
        init(url: URL, done: @escaping () -> Void) { self.url = url; self.done = done }
        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
            try? FileManager.default.removeItem(at: url)
            done()
        }
        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
            try? FileManager.default.removeItem(at: url)
            done()
        }
    }
}

struct ImportGameView: View {
    let folder: () -> Void
    let archive: () -> Void
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationView {
            ScrollView {
                VStack(alignment: .leading, spacing: 24) {
                    VStack(spacing: 0) {
                        Button(action: folder) {
                            HubActionLabel(title: "文件夹 / 多碟", symbol: "folder.badge.plus")
                        }
                        Divider()
                        Button(action: archive) {
                            HubActionLabel(title: "压缩包 / 光盘", symbol: "archivebox")
                        }
                    }.buttonStyle(.plain).modifier(HubCard())
                }.padding(20).frame(maxWidth: 700).frame(maxWidth: .infinity)
            }.background(HubTheme.background.ignoresSafeArea())
                .navigationTitle("导入游戏").navigationBarTitleDisplayMode(.inline)
                .toolbar { ToolbarItem(placement: .cancellationAction) { Button("取消") { dismiss() } } }
        }.navigationViewStyle(.stack).modifier(HubAppearanceModifier())
    }
}
