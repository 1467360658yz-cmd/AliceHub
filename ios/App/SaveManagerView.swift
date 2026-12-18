import SwiftUI
import UniformTypeIdentifiers

struct SaveManagerView: View {
    let game: Game
    let saveDirectoryName: String
    @Environment(\.dismiss) private var dismiss
    @Environment(\.hubThemeRevision) private var themeRevision
    @HubLocalizedText private var localized
    @AppStorage(OnlineInstall.storageKey) private var onlineInstallEnabled = false
    private struct ResolvedConfig: Sendable {
        let bootEntry: String
        let saveFolder: String
        let ainPath: String?
    }

    private struct BackupItem: Identifiable, Sendable {
        let url: URL
        let timestamp: String
        var id: String { url.path }
    }

    private struct LoadedState {
        let config: ResolvedConfig
        let entries: [SaveManager.FileEntry]
        let backups: [BackupItem]
        let conflicts: [String]
        let webDavConflicts: [WebDavSaveSync.ConflictEntry]
    }

    @State private var entries: [SaveManager.FileEntry] = []
    @State private var backups: [BackupItem] = []
    @State private var resolvedConfig: ResolvedConfig?
    @State private var conflicts: [String] = []
    @State private var webDavConflicts: [WebDavSaveSync.ConflictEntry] = []
    @State private var allCgPack: AllCgSavePack?
    @State private var picker: SavePickerRequest?
    @State private var busy = false
    @State private var busyText: String?
    @State private var message: String?
    @State private var confirmation: SaveConfirmation?
    @State private var naming: SaveNaming?

    private var canonicalGameID: String? {
        AllCgSaveCatalog.canonicalGameID(for: game)
    }

    private var allCgTaskKey: String {
        "\(onlineInstallEnabled):\(canonicalGameID ?? "")"
    }

    private static func resolveConfig(
        gameURL: URL,
        gameID: String,
        isSystem4: Bool,
        saveDirectoryName: String
    ) -> ResolvedConfig {
        guard isSystem4 else {
            return ResolvedConfig(bootEntry: "", saveFolder: "SaveData", ainPath: nil)
        }
        let configured = UserDefaults.standard.string(forKey: "hub.system4BootEntry." + gameID) ?? ""
        let bootEntry: String
        if let info = try? GameLibrary.launchInfo(gameURL, bootEntry: configured) {
            bootEntry = info.target.standardizedFileURL.path == gameURL.standardizedFileURL.path ? "" : info.target.lastPathComponent
        } else {
            bootEntry = configured
        }
        let isDsr = saveDirectoryName.hasSuffix(GameLibrary.daiSengokuSaveDirSuffix)
        let saveFolder = SaveManager.resolveSaveFolder(in: gameURL, bootEntry: bootEntry, isDaiSengokuSave: isDsr)
        let isDsrForAin = isDsr || saveFolder.caseInsensitiveCompare("SaveDataDSR") == .orderedSame
        let ainPath = SaveManager.resolveAinPath(in: gameURL, bootEntry: bootEntry, isDaiSengokuSave: isDsrForAin)
        return ResolvedConfig(bootEntry: bootEntry, saveFolder: saveFolder, ainPath: ainPath)
    }

    private static func makeManager(
        game: Game,
        saveDirectoryName: String,
        config: ResolvedConfig
    ) -> SaveManager {
        let resolvedAinPath = config.ainPath
        return SaveManager(
            game: saveDirectoryName,
            saveFolder: config.saveFolder,
            hasXSystem4OnlyState: { savedata_file_has_xsystem4_only_state($0.path) }
        ) { source, destination in
            let ok: Bool
            if let resolvedAinPath {
                ok = savedata_export_pc_file_with_ain(source.path, destination.path, resolvedAinPath)
            } else {
                ok = savedata_export_pc_file_with_ain(source.path, destination.path, nil)
            }
            guard ok else { throw SaveManager.Failure.conversionFile(source.lastPathComponent) }
        }
    }

    private static func runExport(
        saveManager: SaveManager,
        config: ResolvedConfig,
        to destination: URL,
        pc: Bool,
        zip: Bool,
        single: SaveManager.FileEntry?
    ) throws -> SaveManager.ExportSummary {
#if os(macOS)
        if pc {
            let targets = try single.map { [$0] } ?? saveManager.list().filter { !SaveManager.isExcludedFromPcExport($0.url.lastPathComponent) }
            let session = MacEngineTool.ExportPCSession(sources: targets.map(\.url), ain: config.ainPath)
            defer { session.cleanup() }
            let batchManager = SaveManager(
                game: saveManager.game,
                directoryURL: saveManager.directory,
                documents: MacPaths.root,
                saveFolder: config.saveFolder,
                hasXSystem4OnlyState: { session.hasXSystem4OnlyState(at: $0) }
            ) { source, target in
                guard session.convert(source: source, destination: target) else {
                    throw SaveManager.Failure.conversionFile(source.lastPathComponent)
                }
            }
            return try batchManager.exportWithReport(to: destination, pc: true, zip: zip, single: single)
        }
#endif
        return try saveManager.exportWithReport(to: destination, pc: pc, zip: zip, single: single)
    }

    private func cachedManager() -> SaveManager {
        let config = resolvedConfig ?? ResolvedConfig(bootEntry: "", saveFolder: "SaveData", ainPath: nil)
        return Self.makeManager(game: game, saveDirectoryName: saveDirectoryName, config: config)
    }

    var body: some View {
        let _ = themeRevision
        NavigationView {
            List {
                Section {
                    HubSectionHeader(title: game.displayName, symbol: "externaldrive")
                }.listRowBackground(HubTheme.surface)
                Section {
                    Button { confirmImport(folder: false) } label: {
                        HubActionLabel(title: "导入文件 / 压缩包", symbol: "square.and.arrow.down")
                    }.buttonStyle(.plain)
                    Button { confirmImport(folder: true) } label: {
                        HubActionLabel(title: "导入文件夹", symbol: "folder")
                    }.buttonStyle(.plain)
                    Menu {
                        Button("导出 PC 存档 · ZIP") { prepareExport(pc: true, zip: true) }
                        Button("导出 PC 存档到文件夹") { prepareExport(pc: true, zip: false) }
                        Button("导出原始存档 · ZIP") { prepareExport(pc: false, zip: true) }
                        Button("导出原始存档到文件夹") { prepareExport(pc: false, zip: false) }
                    } label: {
                        HubActionLabel(title: "导出存档", symbol: "square.and.arrow.up")
                    }.disabled(entries.isEmpty)
                    Button("清空存档", role: .destructive) {
                        confirmation = SaveConfirmation("确定清空全部 %lld 个存档文件吗？此操作不可恢复。", entries.count) {
                            operate { saveManager, _ in try SaveSyncFolder.clear(using: saveManager); return hubText("已清空存档") }
                        }
                    }.disabled(entries.isEmpty)
                }.listRowBackground(HubTheme.surface)
                if onlineInstallEnabled, let pack = allCgPack {
                    Section(header: Text("在线全CG存档")) {
                        Button { confirmInstallAllCg(pack) } label: {
                            HStack(spacing: 14) {
                                Image(systemName: "photo.on.rectangle.angled")
                                    .font(.system(size: 18, weight: .medium))
                                    .foregroundColor(HubTheme.primary)
                                    .frame(width: 42, height: 42)
                                    .background(HubTheme.variant)
                                    .clipShape(RoundedRectangle(cornerRadius: 12))
                                VStack(alignment: .leading, spacing: 4) {
                                    Text("下载并导入全CG存档")
                                        .font(.body.weight(.semibold))
                                        .foregroundColor(HubTheme.text)
                                    Text(allCgPackSubtitle(pack))
                                        .font(.caption)
                                        .foregroundColor(HubTheme.secondary)
                                        .fixedSize(horizontal: false, vertical: true)
                                }
                                Spacer(minLength: 8)
                                Image(systemName: "arrow.down.circle")
                                    .font(.body.weight(.semibold))
                                    .foregroundColor(HubTheme.primary)
                            }
                            .padding(.vertical, 7)
                            .contentShape(Rectangle())
                        }
                        .buttonStyle(.plain)
                        .disabled(busy)
                    }.listRowBackground(HubTheme.surface)
                }
                if !conflicts.isEmpty {
                    Section(header: Text("同步冲突")) {
                        ForEach(conflicts, id: \.self) { path in
                            VStack(alignment: .leading, spacing: 8) {
                                Label(path, systemImage: "exclamationmark.triangle").font(.subheadline.weight(.medium))
                                HStack(spacing: 12) {
                                    Button("保留本机") {
                                        operate { saveManager, _ in
                                            try SaveSyncFolder.resolveConflict(game: saveDirectoryName, path: path, keepLocal: true)
                                            return hubText("已保留本机版本：%@", path)
                                        }
                                    }.buttonStyle(.bordered)
                                    Button("保留云端") {
                                        operate { saveManager, _ in
                                            try SaveSyncFolder.resolveConflict(game: saveDirectoryName, path: path, keepLocal: false)
                                            return hubText("已恢复云端版本：%@", path)
                                        }
                                    }.buttonStyle(.bordered)
                                }
                            }.padding(.vertical, 4)
                        }
                    }.listRowBackground(HubTheme.surface)
                }
                if !webDavConflicts.isEmpty {
                    Section(header: Text("WebDAV 同步冲突")) {
                        ForEach(webDavConflicts) { conflict in
                            VStack(alignment: .leading, spacing: 8) {
                                Label(conflict.relativePath, systemImage: "exclamationmark.triangle")
                                    .font(.subheadline.weight(.medium))
                                if let conflictFileName = conflict.conflictURL?.lastPathComponent {
                                    Text(localized("冲突副本：%@", conflictFileName))
                                        .font(.caption)
                                        .foregroundColor(.secondary)
                                }
                                HStack(spacing: 12) {
                                    Button("保留本地") {
                                        operate { saveManager, _ in
                                            try WebDavSaveSync.resolveConflictKeepLocal(
                                                game: saveDirectoryName,
                                                path: conflict.relativePath,
                                                localDirectory: saveManager.directory
                                            )
                                            return hubText("已保留本地版本并覆盖云端：%@", conflict.relativePath)
                                        }
                                    }.buttonStyle(.bordered)
                                    Button("采用云端") {
                                        operate { saveManager, _ in
                                            try WebDavSaveSync.resolveConflictKeepCloud(
                                                game: saveDirectoryName,
                                                path: conflict.relativePath,
                                                localDirectory: saveManager.directory
                                            )
                                            return hubText("已采用云端版本：%@", conflict.relativePath)
                                        }
                                    }.buttonStyle(.bordered)
                                }
                            }.padding(.vertical, 4)
                        }
                    }.listRowBackground(HubTheme.surface)
                }
                if !backups.isEmpty {
                    Section(header: Text("恢复备份")) {
                        ForEach(backups) { backup in
                            Button(localized("恢复备份（%@）", backup.timestamp)) {
                                confirmation = SaveConfirmation("用 %@ 的备份替换当前存档吗？当前存档会先自动备份。", backup.timestamp) {
                                    operate { saveManager, _ in
                                        try saveManager.restore(backup.url)
                                        SaveSyncFolder.clearConflictsAfterLocalReplace(game: saveDirectoryName)
                                        return hubText("已恢复备份")
                                    }
                                }
                            }
                        }
                    }
                }
                Section(header: Text(localized("%lld 个文件", entries.count))) {
                    if entries.isEmpty {
                        HubSectionHeader(title: "暂无存档", symbol: "doc")
                    }
                    ForEach(entries) { entry in
                        VStack(alignment: .leading, spacing: 7) {
                            Label(entry.path, systemImage: "doc.text").font(.subheadline.weight(.medium))
                            Text("\(ByteCountFormatter.string(fromByteCount: Int64(entry.size), countStyle: .file)) · \(entry.modified.formatted())")
                                .font(.caption).foregroundColor(.secondary)
                        }.padding(.vertical, 6)
                        .contextMenu {
                            Button("导出原始存档") { prepareExport(pc: false, zip: false, single: entry) }
                            Button("导出 PC 存档") { prepareExport(pc: true, zip: false, single: entry) }
                            Button("备份存档") { askName(for: entry, copy: true) }
                            Button("重命名") { askName(for: entry, copy: false) }
                            Button("删除存档", role: .destructive) {
                                confirmation = SaveConfirmation("确定删除 %@？", entry.path) {
                                    operate { saveManager, _ in try SaveSyncFolder.delete(entry, using: saveManager); return hubText("已删除 %@", entry.path) }
                                }
                            }
                        }
                    }
                }.listRowBackground(HubTheme.surface)
            }
            .listStyle(.insetGrouped).modifier(HubListStyle())
            .navigationTitle("存档管理")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("完成") { dismiss() }.disabled(busy) } }
            .disabled(busy)
            .overlay { if busy { ProgressView(busyText ?? localized("正在处理，请稍候…")).padding().background(.regularMaterial).cornerRadius(12) } }
        }
        .navigationViewStyle(.stack).modifier(HubAppearanceModifier())
        .interactiveDismissDisabled(busy)
        .task { await refreshAsync() }
        .task(id: allCgTaskKey) { await loadAllCgPack() }
        .sheet(item: $naming) { item in
            SaveNameView(item: item, manager: cachedManager()) { name, overwrite in
                naming = nil
                if !item.copy && name == item.entry.url.lastPathComponent { return }
                operate { saveManager, _ in
                    if item.copy {
                        try saveManager.duplicate(item.entry, named: name, overwrite: overwrite)
                        return hubText("已备份为 %@", name)
                    }
                    try SaveSyncFolder.rename(item.entry, named: name, using: saveManager)
                    return hubText("已重命名为 %@", name)
                }
            }
        }
        .sheet(item: $picker) { request in
            SaveDocumentPicker(request: request) { urls in
                picker = nil
                switch request.kind {
                case .importFiles, .importFolder:
                    guard !urls.isEmpty else { return }
                    operate { saveManager, _ in
                        try saveManager.importURLs(urls, folder: request.kind == .importFolder)
                        SaveSyncFolder.clearConflictsAfterLocalReplace(game: saveDirectoryName)
                        return hubText("存档导入完成")
                    }
                case .folder(let pc):
                    guard let url = urls.first else { return }
                    operate { saveManager, config in
                        let access = url.startAccessingSecurityScopedResource()
                        defer { if access { url.stopAccessingSecurityScopedResource() } }
                        return exportMessage(try Self.runExport(saveManager: saveManager, config: config, to: url, pc: pc, zip: false, single: nil), pc: pc)
                    }
                case .exportFile(let url, let result):
                    try? FileManager.default.removeItem(at: url.deletingLastPathComponent())
                    if !urls.isEmpty { message = result }
                }
            }
        }
        .alert("存档管理", isPresented: Binding(get: { message != nil }, set: { if !$0 { message = nil } })) {
            Button("好", role: .cancel) { message = nil }
        } message: { Text(message ?? "") }
        .alert(item: $confirmation) { item in
            Alert(title: Text("存档管理"), message: Text(item.text(in: localized.language)), primaryButton: .default(Text("确定"), action: item.action), secondaryButton: .cancel(Text("取消")))
        }
    }

    private func askName(for entry: SaveManager.FileEntry, copy: Bool) {
        naming = SaveNaming(entry: entry, copy: copy)
    }

    @MainActor
    private func refreshAsync() async {
        let gameSnapshot = game
        let dirName = saveDirectoryName
        let cachedConfig = resolvedConfig
        let outcome: Result<LoadedState, Error> = await Task.detached(priority: .userInitiated) {
            do {
                let config = cachedConfig ?? Self.resolveConfig(
                    gameURL: gameSnapshot.url,
                    gameID: gameSnapshot.id,
                    isSystem4: gameSnapshot.engine == .system4,
                    saveDirectoryName: dirName
                )
                let saveManager = Self.makeManager(game: gameSnapshot, saveDirectoryName: dirName, config: config)
                let listed = try saveManager.list()
                let rawBackups = try saveManager.backups()
                let formatter = DateFormatter()
                formatter.dateFormat = "yyyy-MM-dd HH:mm:ss"
                let formattedBackups = rawBackups.map { url in
                    let date = (try? url.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? Date()
                    return BackupItem(url: url, timestamp: formatter.string(from: date))
                }
                let loadedConflicts = SaveSyncFolder.conflictedPaths(game: dirName)
                let loadedWebDavConflicts = WebDavSaveSync.listConflicts(game: dirName, localDirectory: saveManager.directory)
                return .success(LoadedState(
                    config: config,
                    entries: listed,
                    backups: formattedBackups,
                    conflicts: loadedConflicts,
                    webDavConflicts: loadedWebDavConflicts
                ))
            } catch {
                return .failure(error)
            }
        }.value
        guard !Task.isCancelled else { return }
        switch outcome {
        case .success(let loaded):
            resolvedConfig = loaded.config
            entries = loaded.entries
            backups = loaded.backups
            conflicts = loaded.conflicts
            webDavConflicts = loaded.webDavConflicts
        case .failure(let error):
            message = error.localizedDescription
        }
    }

    private func operate(onSyncQueue: Bool = true, _ work: @escaping (SaveManager, ResolvedConfig) throws -> String) {
        busy = true
        let gameSnapshot = game
        let dirName = saveDirectoryName
        let cachedConfig = resolvedConfig
        let run: () -> Void = {
            let result: String
            do {
                let config = cachedConfig ?? Self.resolveConfig(
                    gameURL: gameSnapshot.url,
                    gameID: gameSnapshot.id,
                    isSystem4: gameSnapshot.engine == .system4,
                    saveDirectoryName: dirName
                )
                let saveManager = Self.makeManager(game: gameSnapshot, saveDirectoryName: dirName, config: config)
                result = try work(saveManager, config)
            } catch {
                result = hubText("操作失败：%@", error.localizedDescription)
            }
            DispatchQueue.main.async {
                busy = false
                busyText = nil
                message = result
                Task { await refreshAsync() }
            }
        }
        if onSyncQueue { SaveSyncFolder.enqueue(run) }
        else { DispatchQueue.global(qos: .userInitiated).async(execute: run) }
    }

    private func allCgPackSubtitle(_ pack: AllCgSavePack) -> String {
        let countText = localized("%lld 个文件", pack.fileCount)
        let sizeText = ByteCountFormatter.string(fromByteCount: pack.size, countStyle: .file)
        let sourceText = pack.source.isEmpty ? "" : localized("来源：%@", pack.source)
        return [countText, sizeText, sourceText].filter { !$0.isEmpty }.joined(separator: " · ")
    }

    @MainActor
    private func loadAllCgPack() async {
        guard onlineInstallEnabled, let gameID = canonicalGameID else {
            allCgPack = nil
            return
        }
        do {
            let manifest = try await AllCgSaveCatalog.fetchManifest()
            guard !Task.isCancelled else { return }
            allCgPack = manifest.pack(for: gameID)
        } catch {
            guard !Task.isCancelled else { return }
            allCgPack = nil
        }
    }

    private func confirmInstallAllCg(_ pack: AllCgSavePack) {
        guard !busy else { return }
        let sizeText = ByteCountFormatter.string(fromByteCount: pack.size, countStyle: .file)
        let sourceText = pack.source.isEmpty ? "2DFan" : pack.source
        confirmation = SaveConfirmation(
            "将下载并导入在线全CG存档（%lld 个文件 · %@ · 来源：%@）。导入前会自动备份当前存档，仅覆盖同名文件并保留其他进度存档，随时可在“恢复备份”中还原。",
            pack.fileCount,
            sizeText,
            sourceText
        ) {
            installAllCg(pack)
        }
    }

    private func installAllCg(_ pack: AllCgSavePack) {
        guard !busy else { return }
        busy = true
        busyText = localized("正在下载全CG存档…")
        Task {
            do {
                let zipURL = try await AllCgSaveCatalog.downloadAndVerifyToFile(pack: pack)
                await MainActor.run {
                    busyText = localized("正在处理，请稍候…")
                    operate { saveManager, _ in
                        defer { try? FileManager.default.removeItem(at: zipURL) }
                        let hadExistingSaves = (try? saveManager.list().isEmpty) == false
                        let mirrorSaveData = AllCgSaveCatalog.normalizeGameID(pack.gameId) == "rance10"
                        let count = try AllCgSaveCatalog.installVerifiedPack(
                            from: zipURL,
                            into: saveManager,
                            mirrorExistingSaveData: mirrorSaveData
                        )
                        SaveSyncFolder.clearConflictsAfterLocalReplace(game: saveDirectoryName)
                        if hadExistingSaves {
                            return hubText("已导入全CG存档（%lld 个文件），原存档已自动备份", count)
                        }
                        return hubText("已导入全CG存档（%lld 个文件）", count)
                    }
                }
            } catch {
                await MainActor.run {
                    busy = false
                    busyText = nil
                    message = hubText("操作失败：%@", error.localizedDescription)
                }
            }
        }
    }

    private func confirmImport(folder: Bool) {
        let action = { picker = SavePickerRequest(kind: folder ? .importFolder : .importFiles) }
        if entries.isEmpty { action() }
        else {
            confirmation = SaveConfirmation("同名存档会被覆盖。导入前会先自动备份当前存档，可在“导入存档”里选择“恢复备份”撤销。", action: action)
        }
    }

    private func exportMessage(_ summary: SaveManager.ExportSummary, pc: Bool) -> String {
        let base: String
        if pc {
            base = summary.converted > 0
                ? hubText("已导出 %lld 个 PC 兼容存档文件，其中 %lld 个已自动转换", summary.exported, summary.converted)
                : hubText("已导出 %lld 个 PC 兼容存档文件", summary.exported)
        } else {
            base = hubText("已导出 %lld 个存档文件", summary.exported)
        }
        guard pc, !summary.xsystem4OnlyFiles.isEmpty else { return base }
        let names = summary.xsystem4OnlyFiles.prefix(5).joined(separator: ", ") +
            (summary.xsystem4OnlyFiles.count > 5 ? "…" : "")
        let warning = hubText(
            "提示：常规槽位存档和全局存档已兼容 PC，但其中 %lld 个中途恢复快照文件（%@）包含仅 xsystem4 支持的界面状态，无法在 Windows PC 版读取。",
            summary.xsystem4OnlyFiles.count,
            names
        )
        return base + "\n\n" + warning
    }

    private func prepareExport(pc: Bool, zip: Bool, single: SaveManager.FileEntry? = nil) {
        guard zip || single != nil else { picker = SavePickerRequest(kind: .folder(pc: pc)); return }
        let gameSnapshot = game
        let dirName = saveDirectoryName
        let cachedConfig = resolvedConfig
        busy = true
        DispatchQueue.global(qos: .userInitiated).async {
            let temporary = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
            do {
                let config = cachedConfig ?? Self.resolveConfig(
                    gameURL: gameSnapshot.url,
                    gameID: gameSnapshot.id,
                    isSystem4: gameSnapshot.engine == .system4,
                    saveDirectoryName: dirName
                )
                let saveManager = Self.makeManager(game: gameSnapshot, saveDirectoryName: dirName, config: config)
                try FileManager.default.createDirectory(at: temporary, withIntermediateDirectories: true)
                let url = temporary.appendingPathComponent(single?.url.lastPathComponent ?? saveManager.exportName(pc: pc))
                let summary = try Self.runExport(saveManager: saveManager, config: config, to: url, pc: pc, zip: zip, single: single)
                DispatchQueue.main.async {
                    busy = false
                    picker = SavePickerRequest(kind: .exportFile(url, exportMessage(summary, pc: pc)))
                }
            } catch {
                try? FileManager.default.removeItem(at: temporary)
                DispatchQueue.main.async { busy = false; message = error.localizedDescription }
            }
        }
    }
}

private struct SaveNaming: Identifiable {
    let entry: SaveManager.FileEntry
    let copy: Bool
    var id: String { entry.id }
    var title: String { copy ? "备份存档" : "重命名" }
    var suggested: String { entry.url.lastPathComponent + (copy ? ".bak" : "") }
}

private struct SaveNameView: View {
    let item: SaveNaming
    let manager: SaveManager
    let submit: (String, Bool) -> Void
    @Environment(\.dismiss) private var dismiss
    @HubLocalizedText private var localized
    @State private var filename: String
    @State private var message: String?
    @State private var existing: String?

    init(item: SaveNaming, manager: SaveManager, submit: @escaping (String, Bool) -> Void) {
        self.item = item
        self.manager = manager
        self.submit = submit
        _filename = State(initialValue: item.suggested)
    }

    var body: some View {
        NavigationView {
            Form {
                Section {
                    TextField("文件名", text: $filename)
                        .textInputAutocapitalization(.never).autocorrectionDisabled()
                        .onSubmit(confirm)
                }.listRowBackground(HubTheme.surface)
                if let message { Text(message).foregroundColor(.red) }
            }
            .modifier(HubListStyle())
            .navigationTitle(LocalizedStringKey(item.title)).navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("取消") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) { Button("确定", action: confirm) }
            }
            .alert("覆盖备份？", isPresented: Binding(get: { existing != nil }, set: { if !$0 { existing = nil } }), presenting: existing) { name in
                Button("覆盖", role: .destructive) { submit(name, true) }
                Button("取消", role: .cancel) {}
            } message: { name in Text(localized("文件“%@”已存在。", name)) }
        }
        .navigationViewStyle(.stack).modifier(HubAppearanceModifier())
    }

    private func confirm() {
        do {
            let target = try manager.destination(for: item.entry, named: filename)
            let name = target.lastPathComponent
            let same = name == item.entry.url.lastPathComponent
            if item.copy && same { throw SaveManager.Failure.invalidName }
            if !same && FileManager.default.fileExists(atPath: target.path) {
                guard item.copy else { throw SaveManager.Failure.nameExists }
                existing = name
            } else {
                submit(name, false)
            }
        } catch { message = error.localizedDescription }
    }
}

private struct SaveConfirmation: Identifiable {
    let id = UUID()
    private let key: String
    private let arguments: [CVarArg]
    let action: () -> Void

    init(_ key: String, _ arguments: CVarArg..., action: @escaping () -> Void) {
        self.key = key
        self.arguments = arguments
        self.action = action
    }

    func text(in language: HubLanguage) -> String {
        language.text(key, arguments: arguments)
    }
}

private struct SavePickerRequest: Identifiable {
    enum Kind: Equatable {
        case importFiles, importFolder, folder(pc: Bool), exportFile(URL, String)
    }
    let id = UUID()
    let kind: Kind
}

private struct SaveDocumentPicker: UIViewControllerRepresentable {
    let request: SavePickerRequest
    let selected: ([URL]) -> Void
    func makeCoordinator() -> Coordinator { Coordinator(selected: selected) }
    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker: UIDocumentPickerViewController
        switch request.kind {
        case .exportFile(let url, _): picker = UIDocumentPickerViewController(forExporting: [url], asCopy: true)
        case .importFiles:
            picker = UIDocumentPickerViewController(forOpeningContentTypes: [.item])
            picker.allowsMultipleSelection = true
        default: picker = UIDocumentPickerViewController(forOpeningContentTypes: [.folder])
        }
        picker.delegate = context.coordinator
        return picker
    }
    func updateUIViewController(_ controller: UIDocumentPickerViewController, context: Context) {}
    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        let selected: ([URL]) -> Void
        init(selected: @escaping ([URL]) -> Void) { self.selected = selected }
        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) { selected(urls) }
        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) { selected([]) }
    }
}
