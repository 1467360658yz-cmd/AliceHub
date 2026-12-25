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
    @AppStorage(HubTargetFps.storageKey) private var targetFpsRaw = HubTargetFps.auto.rawValue
#if os(iOS)
    @AppStorage(HubScreenAwake.storageKey) private var keepScreenOn = true
    @ObservedObject private var privacyStore = HubPrivacyStore.shared
    @State private var showingPrivacyPopup = false
#endif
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
    @State private var webdavConfig: WebDavConfig = WebDavSaveSync.loadConfig()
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

    private var webdavStatusLabel: String {
        if !webdavConfig.isConfigured { return localized("未配置") }
        let state: String
        if !webdavConfig.enabled {
            state = localized("已停用")
        } else {
            state = webdavConfig.autoSync ? localized("自动同步") : localized("手动同步")
        }
        return "\(webdavConfig.syncProtocol.displayName) · \(state)"
    }

    private func refreshWebDavStatus() {
        webdavConfig = WebDavSaveSync.loadConfig()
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
#if os(iOS)
                    Button { showingPrivacyPopup = true } label: {
                        HStack(spacing: 14) {
                            Image(systemName: "lock.shield").font(.system(size: 18, weight: .medium))
                                .foregroundColor(HubTheme.primary)
                                .frame(width: 42, height: 42).background(HubTheme.variant)
                                .clipShape(RoundedRectangle(cornerRadius: 12))
                            Text("隐私设置").font(.body.weight(.semibold)).foregroundColor(HubTheme.text)
                            Spacer(minLength: 8)
                            Text(privacyStore.statusSummary(localized: localized))
                                .font(.caption.weight(.medium))
                                .foregroundColor(HubTheme.secondary)
                            Image(systemName: "chevron.right").font(.caption.weight(.semibold)).foregroundColor(HubTheme.secondary)
                        }.padding(.vertical, 4).contentShape(Rectangle())
                    }.buttonStyle(.plain)
#endif
                }.listRowBackground(HubTheme.surface)
                Section("显示与性能") {
                    Picker("目标帧率", selection: Binding(
                        get: { HubTargetFps.resolve(targetFpsRaw) },
                        set: { targetFpsRaw = $0.rawValue }
                    )) {
                        ForEach(HubTargetFps.allCases) { option in
                            Text(option == .auto ? localized(option.labelKey) : option.labelKey).tag(option)
                        }
                    }
#if os(iOS)
                    Toggle("游戏中保持屏幕常亮", isOn: $keepScreenOn)
#endif
                    NavigationLink {
                        CustomFontSettingsView(
                            game: nil,
                            documents: games.deletingLastPathComponent(),
                            presentedAsSheet: false
                        )
                    } label: {
                        HubActionLabel(title: "字体管理", symbol: "textformat", navigates: false)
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
                    NavigationLink {
                        WebDavSettingsView(gamesDir: games, parentSyncing: $syncing, canSync: true) {
                            refreshWebDavStatus()
                        }
                    } label: {
                        HStack(spacing: 14) {
                            Image(systemName: "icloud.and.arrow.up").font(.system(size: 18, weight: .medium))
                                .foregroundColor(HubTheme.primary)
                                .frame(width: 42, height: 42).background(HubTheme.variant)
                                .clipShape(RoundedRectangle(cornerRadius: 12))
                            Text("存档云同步").font(.body.weight(.semibold)).foregroundColor(HubTheme.text)
                            Spacer(minLength: 8)
                            Text(webdavStatusLabel)
                                .font(.caption.weight(.medium))
                                .foregroundColor(HubTheme.primaryChip)
                                .padding(.horizontal, 9).padding(.vertical, 5)
                                .background(HubTheme.primaryChipBackground)
                                .clipShape(Capsule())
                        }.padding(.vertical, 4).contentShape(Rectangle())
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
                    NavigationLink { AiTranslateSettingsView() } label: {
                        HubActionLabel(title: "AI 实时翻译", symbol: "globe", navigates: false)
                    }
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
#if os(iOS)
            .overlay {
                if showingPrivacyPopup {
                    HubPrivacySettingsPopup {
                        showingPrivacyPopup = false
                    }
                }
            }
#endif
            .task {
                refreshWebDavStatus()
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

private struct WebDavSettingsView: View {
    let gamesDir: URL
    @Binding var parentSyncing: Bool
    let canSync: Bool
    let onChanged: () -> Void
    @HubLocalizedText private var localized
    @State private var savedConfig: WebDavConfig = WebDavSaveSync.loadConfig()

    private func protocolColor(_ proto: SyncProtocol) -> Color {
        switch proto {
        case .smb: return Color(red: 0.10, green: 0.46, blue: 0.82)
        case .sftp: return Color(red: 0.18, green: 0.49, blue: 0.20)
        case .webdav: return Color(red: 0.96, green: 0.49, blue: 0.00)
        case .ftp: return Color(red: 0.56, green: 0.14, blue: 0.67)
        case .nfs: return Color(red: 0.00, green: 0.59, blue: 0.65)
        }
    }

    private func protocolSymbol(_ proto: SyncProtocol) -> String {
        switch proto {
        case .smb: return "server.rack"
        case .sftp: return "lock.fill"
        case .webdav: return "globe"
        case .ftp: return "tray.full.fill"
        case .nfs: return "list.bullet.rectangle.fill"
        }
    }

    private func protocolSubtitle(_ proto: SyncProtocol) -> String {
        switch proto {
        case .smb: return localized("Windows 共享、Mac 文件共享、Samba 与主流 NAS。")
        case .sftp: return localized("SSH 文件传输：Linux 服务器、NAS 与开启远程登录的 Mac。")
        case .webdav: return localized("群晖、威联通、坚果云等 WebDAV 服务器。")
        case .ftp: return localized("FTP 与 FTPS 服务器、NAS 与主机空间。")
        case .nfs: return localized("Linux、NAS 与 Unix 服务器的 NFS 网络文件系统。")
        }
    }

    var body: some View {
        List {
            Section("同步协议") {
                ForEach(SyncProtocol.uiOrder) { proto in
                    NavigationLink {
                        WebDavProtocolConfigView(
                            targetProtocol: proto,
                            gamesDir: gamesDir,
                            parentSyncing: $parentSyncing,
                            canSync: canSync
                        ) {
                            savedConfig = WebDavSaveSync.loadConfig()
                            onChanged()
                        }
                    } label: {
                        HStack(spacing: 12) {
                            Image(systemName: protocolSymbol(proto))
                                .font(.system(size: 16, weight: .semibold))
                                .foregroundColor(.white)
                                .frame(width: 34, height: 34)
                                .background(protocolColor(proto))
                                .clipShape(RoundedRectangle(cornerRadius: 8))
                            VStack(alignment: .leading, spacing: 2) {
                                HStack(spacing: 6) {
                                    Text(proto.displayName)
                                        .font(.body.weight(.semibold))
                                        .foregroundColor(HubTheme.text)
                                    if savedConfig.isConfigured && savedConfig.syncProtocol == proto {
                                        Text(localized(savedConfig.enabled ? "已启用" : "已停用"))
                                            .font(.caption2.weight(.medium))
                                            .foregroundColor(HubTheme.primaryChip)
                                            .padding(.horizontal, 7).padding(.vertical, 2)
                                            .background(HubTheme.primaryChipBackground)
                                            .clipShape(Capsule())
                                    }
                                }
                                Text(protocolSubtitle(proto))
                                    .font(.caption)
                                    .foregroundColor(HubTheme.secondary)
                                    .fixedSize(horizontal: false, vertical: true)
                            }
                        }
                        .padding(.vertical, 3)
                    }
                }
            }.listRowBackground(HubTheme.surface)
        }
        .listStyle(.insetGrouped).modifier(HubListStyle())
        .navigationTitle("存档云同步").navigationBarTitleDisplayMode(.inline)
        .onAppear { savedConfig = WebDavSaveSync.loadConfig() }
    }
}

private struct WebDavProtocolConfigView: View {
    let targetProtocol: SyncProtocol
    let gamesDir: URL
    @Binding var parentSyncing: Bool
    let canSync: Bool
    let onChanged: () -> Void
    @HubLocalizedText private var localized
    @State private var enabled = true
    @State private var autoSync = true
    @State private var syncAllGames = true
    @State private var selectedGames: Set<String> = []
    @State private var serverUrl = ""
    @State private var username = ""
    @State private var password = ""
    @State private var smbDomain = ""
    @State private var sshPrivateKey = ""
    @State private var tlsInsecure = false
    @State private var remotePath = WebDavConfig.defaultRemotePath
    @State private var showPassword = false
    @State private var hasSavedConfig = false
    @State private var busy = false
    @State private var feedbackText: String?
    @State private var feedbackIsError = false
    @State private var confirmClear = false
    @State private var loadedOnce = false

    private func loadInitial(force: Bool = false) {
        if loadedOnce && !force { return }
        loadedOnce = true
        let cfg = WebDavSaveSync.loadConfig()
        let same = cfg.isConfigured && cfg.syncProtocol == targetProtocol
        hasSavedConfig = same
        enabled = same ? cfg.enabled : true
        autoSync = cfg.autoSync
        syncAllGames = cfg.syncAllGames
        selectedGames = Set(cfg.selectedGames)
        serverUrl = same ? cfg.serverUrl : ""
        username = same ? cfg.username : ""
        password = same ? cfg.password : ""
        smbDomain = same ? cfg.smbDomain : ""
        sshPrivateKey = same ? cfg.sshPrivateKey : ""
        tlsInsecure = same ? cfg.tlsInsecure : false
        remotePath = cfg.remotePath.isEmpty ? WebDavConfig.defaultRemotePath : cfg.remotePath
    }

    private func draftConfig() -> WebDavConfig {
        let trimmedPath = remotePath.trimmingCharacters(in: .whitespacesAndNewlines)
        return WebDavConfig(
            enabled: enabled,
            autoSync: autoSync,
            serverUrl: serverUrl.trimmingCharacters(in: .whitespacesAndNewlines),
            username: targetProtocol.supportsAuth ? username.trimmingCharacters(in: .whitespacesAndNewlines) : "",
            password: targetProtocol.supportsAuth ? password : "",
            remotePath: trimmedPath.isEmpty ? WebDavConfig.defaultRemotePath : trimmedPath,
            syncAllGames: syncAllGames,
            selectedGames: syncAllGames ? [] : Array(selectedGames).sorted(),
            syncProtocol: targetProtocol,
            smbDomain: targetProtocol.supportsSmbDomain ? smbDomain.trimmingCharacters(in: .whitespacesAndNewlines) : "",
            sshPrivateKey: targetProtocol.supportsSshKey ? sshPrivateKey.trimmingCharacters(in: .whitespacesAndNewlines) : "",
            tlsInsecure: targetProtocol.supportsTlsInsecure ? tlsInsecure : false
        )
    }

    private func saveSettings() {
        let cfg = draftConfig()
        if cfg.enabled && !cfg.isConfigured {
            feedbackIsError = true
            feedbackText = localized("请输入 WebDAV 服务器地址。")
            return
        }
        do {
            if cfg.isConfigured {
                try WebDavSaveSync.saveConfig(cfg)
                hasSavedConfig = true
            } else {
                WebDavSaveSync.clearConfig()
                hasSavedConfig = false
            }
            feedbackIsError = false
            feedbackText = localized("已保存 WebDAV 设置。")
            onChanged()
        } catch {
            feedbackIsError = true
            feedbackText = error.localizedDescription
        }
    }

    private func testConnection() {
        let cfg = draftConfig()
        guard cfg.isConfigured else {
            feedbackIsError = true
            feedbackText = localized("请输入 WebDAV 服务器地址。")
            return
        }
        busy = true
        feedbackIsError = false
        feedbackText = localized("正在测试连接…")
        SaveSyncFolder.enqueue {
            let err: String?
            do {
                try WebDavSaveSync.testConnection(config: cfg)
                err = nil
            } catch {
                err = error.localizedDescription
            }
            DispatchQueue.main.async {
                busy = false
                if let err {
                    feedbackIsError = true
                    feedbackText = localized("连接失败：%@", err)
                } else {
                    feedbackIsError = false
                    feedbackText = localized("连接成功。")
                }
            }
        }
    }

    private func syncNow() {
        guard canSync else {
            feedbackIsError = true
            feedbackText = localized("请先关闭正在运行的游戏再执行全量同步。")
            return
        }
        let cfg = draftConfig()
        guard cfg.isConfigured else {
            feedbackIsError = true
            feedbackText = localized("请输入 WebDAV 服务器地址。")
            return
        }
        guard cfg.syncAllGames || !cfg.selectedGames.isEmpty else {
            feedbackIsError = true
            feedbackText = localized("请先选择至少一款要同步的游戏。")
            return
        }
        do {
            try WebDavSaveSync.saveConfig(cfg)
            hasSavedConfig = true
            onChanged()
        } catch {
            feedbackIsError = true
            feedbackText = error.localizedDescription
            return
        }
        busy = true
        parentSyncing = true
        feedbackIsError = false
        feedbackText = localized("正在同步存档…")
        SaveSyncFolder.enqueue {
            let text: String
            let isError: Bool
            do {
                let summary = try WebDavSaveSync.syncAll(mode: .twoWay, configOverride: cfg)
                if summary.pulled == 0 && summary.pushed == 0 && summary.conflicts == 0 {
                    text = hubText("存档已是最新。")
                } else if summary.conflicts > 0 {
                    text = hubText("同步完成：拉取 %lld，上传 %lld，冲突保留副本 %lld。", summary.pulled, summary.pushed, summary.conflicts)
                } else {
                    text = hubText("同步完成：拉取 %lld，上传 %lld。", summary.pulled, summary.pushed)
                }
                isError = false
            } catch {
                text = hubText("同步失败：%@", error.localizedDescription)
                isError = true
            }
            DispatchQueue.main.async {
                busy = false
                parentSyncing = false
                feedbackIsError = isError
                feedbackText = text
                onChanged()
            }
        }
    }

    var body: some View {
        List {
            Section {
                Toggle("启用存档同步", isOn: $enabled)
                Toggle("自动同步", isOn: $autoSync)
                NavigationLink {
                    WebDavGamePickerView(
                        gamesDir: gamesDir,
                        syncAllGames: $syncAllGames,
                        selectedGames: $selectedGames
                    )
                } label: {
                    HStack {
                        Text("同步游戏").foregroundColor(HubTheme.text)
                        Spacer()
                        Text(syncAllGames ? localized("全部游戏") : localized("已选 %lld 款", selectedGames.count))
                            .foregroundColor(HubTheme.secondary)
                    }
                }
            } header: {
                Text("同步选项")
            } footer: {
                Text("启动游戏前双向同步，切到后台或退出游戏时自动上传；冲突时保留副本，覆盖前自动备份。")
            }.listRowBackground(HubTheme.surface).disabled(busy)

            Section("服务器") {
                VStack(alignment: .leading, spacing: 4) {
                    Text("服务器地址").font(.caption).foregroundColor(HubTheme.secondary)
                    TextField("", text: $serverUrl, prompt: Text(verbatim: targetProtocol.urlPlaceholder))
                        .disableAutocorrection(true).textInputAutocapitalization(.never)
                }
                if targetProtocol.supportsAuth {
                    VStack(alignment: .leading, spacing: 4) {
                        Text("用户名").font(.caption).foregroundColor(HubTheme.secondary)
                        TextField("", text: $username)
                            .disableAutocorrection(true).textInputAutocapitalization(.never)
                    }
                    VStack(alignment: .leading, spacing: 4) {
                        Text(targetProtocol == .sftp ? localized("密码 / 私钥口令") : localized("密码"))
                            .font(.caption).foregroundColor(HubTheme.secondary)
                        HStack {
                            if showPassword {
                                TextField("", text: $password)
                                    .disableAutocorrection(true).textInputAutocapitalization(.never)
                            } else {
                                SecureField("", text: $password)
                                    .disableAutocorrection(true).textInputAutocapitalization(.never)
                            }
                            Button(localized(showPassword ? "隐藏密码" : "显示密码")) {
                                showPassword.toggle()
                            }.font(.caption.weight(.medium)).foregroundColor(HubTheme.primary)
                        }
                    }
                }
                if targetProtocol.supportsSmbDomain {
                    VStack(alignment: .leading, spacing: 4) {
                        Text("域 / 工作组（可选）").font(.caption).foregroundColor(HubTheme.secondary)
                        TextField("", text: $smbDomain, prompt: Text(verbatim: "WORKGROUP"))
                            .disableAutocorrection(true).textInputAutocapitalization(.never)
                    }
                }
                if targetProtocol.supportsSshKey {
                    VStack(alignment: .leading, spacing: 4) {
                        HStack {
                            Text("SSH 私钥（可选）").font(.caption).foregroundColor(HubTheme.secondary)
                            Spacer()
                            if !sshPrivateKey.isEmpty {
                                Button(localized("清除私钥")) { sshPrivateKey = "" }
                                    .font(.caption.weight(.medium)).foregroundColor(HubTheme.primary)
                            }
                        }
                        TextEditor(text: $sshPrivateKey)
                            .font(.system(.caption, design: .monospaced))
                            .frame(minHeight: 72, maxHeight: 120)
                            .disableAutocorrection(true)
                    }
                }
                if targetProtocol.supportsTlsInsecure {
                    Toggle("允许自签名 TLS 证书", isOn: $tlsInsecure)
                }
                VStack(alignment: .leading, spacing: 4) {
                    Text("远程路径").font(.caption).foregroundColor(HubTheme.secondary)
                    TextField("", text: $remotePath, prompt: Text(verbatim: "/AliceHub/Saves"))
                        .disableAutocorrection(true).textInputAutocapitalization(.never)
                }
            }.listRowBackground(HubTheme.surface).disabled(busy)

            Section {
                Button { saveSettings() } label: {
                    HubActionLabel(title: "保存配置", symbol: "checkmark.circle", navigates: false)
                }.buttonStyle(.plain).disabled(busy)
                Button { testConnection() } label: {
                    HubActionLabel(title: "测试连接", symbol: "network", navigates: false)
                }.buttonStyle(.plain).disabled(busy)
                Button { syncNow() } label: {
                    HStack {
                        HubActionLabel(title: busy ? "正在同步…" : "立即同步全部存档", symbol: "arrow.triangle.2.circlepath", navigates: false)
                        if busy { ProgressView() }
                    }
                }.buttonStyle(.plain).disabled(busy || !canSync)
                if hasSavedConfig {
                    Button { confirmClear = true } label: {
                        HubActionLabel(title: "清除配置", symbol: "trash", destructive: true, navigates: false)
                    }.buttonStyle(.plain).disabled(busy)
                }
            } footer: {
                if let feedbackText {
                    Text(feedbackText)
                        .foregroundColor(feedbackIsError ? .red : HubTheme.secondary)
                }
            }.listRowBackground(HubTheme.surface)
        }
        .listStyle(.insetGrouped).modifier(HubListStyle())
        .navigationTitle(targetProtocol.displayName).navigationBarTitleDisplayMode(.inline)
        .navigationBarBackButtonHidden(busy)
        .onAppear { loadInitial() }
        .alert("清除配置", isPresented: $confirmClear) {
            Button("取消", role: .cancel) {}
            Button("清除配置", role: .destructive) {
                WebDavSaveSync.clearConfig()
                loadInitial(force: true)
                feedbackIsError = false
                feedbackText = nil
                onChanged()
            }
        } message: {
            Text("仅移除本地 WebDAV 配置，不会删除本机或云端存档。")
        }
    }
}

private struct WebDavGamePickerView: View {
    let gamesDir: URL
    @Binding var syncAllGames: Bool
    @Binding var selectedGames: Set<String>
    @HubLocalizedText private var localized
    @State private var availableGames: [String] = []

    var body: some View {
        List {
            Section {
                Toggle("同步全部游戏", isOn: $syncAllGames)
            }.listRowBackground(HubTheme.surface)

            if !syncAllGames {
                Section {
                    if availableGames.isEmpty {
                        Text("暂未发现已安装游戏或本地存档。")
                            .foregroundColor(HubTheme.secondary)
                    } else {
                        ForEach(availableGames, id: \.self) { key in
                            let isSelected = selectedGames.contains(key)
                            Button {
                                if isSelected {
                                    selectedGames.remove(key)
                                } else {
                                    selectedGames.insert(key)
                                }
                            } label: {
                                HStack {
                                    Text(key).foregroundColor(HubTheme.text)
                                    Spacer()
                                    if isSelected {
                                        Image(systemName: "checkmark")
                                            .font(.body.weight(.semibold))
                                            .foregroundColor(HubTheme.primary)
                                    }
                                }.contentShape(Rectangle())
                            }.buttonStyle(.plain)
                        }
                    }
                } header: {
                    HStack {
                        Text("选择同步游戏")
                        Spacer()
                        if !availableGames.isEmpty {
                            Button(localized(selectedGames.count == availableGames.count ? "清空" : "全选")) {
                                if selectedGames.count == availableGames.count {
                                    selectedGames.removeAll()
                                } else {
                                    selectedGames = Set(availableGames)
                                }
                            }.font(.caption.weight(.medium)).foregroundColor(HubTheme.primary)
                        }
                    }
                }.listRowBackground(HubTheme.surface)
            }
        }
        .listStyle(.insetGrouped).modifier(HubListStyle())
        .navigationTitle("选择同步游戏").navigationBarTitleDisplayMode(.inline)
        .onAppear {
            let docs = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
            availableGames = WebDavSaveSync.availableGameKeys(
                gamesDir: gamesDir,
                documents: docs,
                extraSelected: Array(selectedGames)
            ) { GameLibrary.resolvedSaveDirectoryName(for: $0, documents: docs) }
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
