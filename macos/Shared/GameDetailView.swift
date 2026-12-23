// Adapted from ios/App/GameDetailView.swift by macos/Scripts/port-pages.py
import SwiftUI

private struct GameDetailInstanceSummary: Equatable {
    let hasMod: Bool
    let statusBadge: String
    let installationLabel: String
}

private struct GameDetailDiskState {
    let gameID: String
    let gameURL: URL
    let bootEntry: String
    let bootEntries: [String]
    let manual: HubToolFiles.Manual?
    let modDescriptor: ModGameDescriptor?
    let uncensoredDescriptor: UncensoredGameDescriptor?
    let uncensoredInstalled: Bool
    let supportsSaveEditor: Bool
    let multiInstanceCatalogID: String?
    let sameGameInstances: [Game]
    let instanceSummaries: [String: GameDetailInstanceSummary]
    let suggestedNewDirName: String?
    let saveDirectoryName: String
    let savesDirectory: URL
    let selectedCustomFont: String?

    func matchesGame(_ game: Game) -> Bool {
        gameID == game.id && gameURL == game.url
    }

    func matches(game: Game, bootEntry currentBootEntry: String) -> Bool {
        matchesGame(game) && bootEntry == currentBootEntry
    }
}

private struct GameDetailTaskKey: Equatable {
    let gameID: String
    let gameURL: URL
    let bootEntry: String
    let gameIDs: [String]
    let installationIDs: [String]
    let reloadToken: Int
}

private struct GameDetailCloneCapabilities: Equatable {
    let sourceID: String
    let hasMod: Bool
    let canRestoreVanilla: Bool
}

private enum GameDetailLoader {
    private static let multiInstanceCatalogIDs: Set<String> = ["rance10", "sengokurance"]

    static func resolveMultiInstanceCatalogID(for item: Game, preclassified: ModGameDescriptor? = nil) -> String? {
        let id = (preclassified ?? ModGameDescriptor.classifyGameRootDir(item.url))?.id
            ?? OnlineGame.catalogEntry(for: item)?.id
            ?? item.artworkKey
        guard let id, multiInstanceCatalogIDs.contains(id) else { return nil }
        return id
    }

    static func computeInstanceSummary(for item: Game) -> GameDetailInstanceSummary {
        let hasMod = ModOverlay.detectInstalledMod(item.url)
        let statusBadge: String
        if hasMod {
            if let info = InstalledModInfo.readOrInfer(item.url) {
                if !info.group.isEmpty && info.group.caseInsensitiveCompare(info.version) != .orderedSame {
                    statusBadge = "\(info.group) · \(info.version)"
                } else {
                    statusBadge = info.version
                }
            } else {
                statusBadge = "MOD"
            }
        } else {
            statusBadge = "原版"
        }
        let installationLabel: String
        if let mod = InstalledModInfo.read(item.url) {
            let group = mod.kind != "cn_patch" && mod.group.caseInsensitiveCompare(mod.version) != .orderedSame
                ? mod.group : ""
            installationLabel = [item.id, group, mod.version].filter { !$0.isEmpty }.joined(separator: " · ")
        } else {
            installationLabel = item.id
        }
        return GameDetailInstanceSummary(hasMod: hasMod, statusBadge: statusBadge, installationLabel: installationLabel)
    }

    static func load(target: Game, bootEntry: String, allGames: [Game], installations: [Game], library: GameLibrary) -> GameDetailDiskState {
        let bootEntries = target.engine == .system4 ? GameLibrary.system4BootEntries(target.url) : []
        let manual = HubToolFiles.manual(in: target.url)
        let rootDescriptor = ModGameDescriptor.classifyGameRootDir(target.url)
        let modDescriptor = rootDescriptor ?? ModGameDescriptor.resolve(for: target)
        let uncensoredDescriptor = UncensoredGameDescriptor.classifyDirectory(target.url)
        let uncensoredInstalled = uncensoredDescriptor != nil ? UncensoredPatchStore.isInstalled(target.url) : false
        let supportsSaveEditor = SaveEditorView.supports(target.url)
        let multiInstanceID = resolveMultiInstanceCatalogID(for: target, preclassified: rootDescriptor)
        let matchingInstances: [Game]
        if let multiInstanceID {
            matchingInstances = allGames.filter { item in
                if item.id == target.id { return true }
                return resolveMultiInstanceCatalogID(for: item) == multiInstanceID
            }
        } else {
            matchingInstances = []
        }
        var summaries: [String: GameDetailInstanceSummary] = [:]
        var seenIDs: Set<String> = []
        for item in [target] + matchingInstances + installations where seenIDs.insert(item.id).inserted {
            summaries[item.id] = computeInstanceSummary(for: item)
        }
        let suggestedName: String? = multiInstanceID.map { id in
            library.suggestNextDirectoryName(basePrefix: id == "sengokurance" ? "SengokuRance" : "Rance10")
        }
        let saveDirName = library.saveDirectoryName(for: target, bootEntry: bootEntry)
        let savesDir = MacPaths.saves(game: target, name: saveDirName, bootEntry: bootEntry, root: library.gamesDirectory.deletingLastPathComponent())
        let selectedCustomFont = target.engine == .legacySystem3 ? nil : library.selectedCustomFontName(for: target)
        return GameDetailDiskState(
            gameID: target.id,
            gameURL: target.url,
            bootEntry: bootEntry,
            bootEntries: bootEntries,
            manual: manual,
            modDescriptor: modDescriptor,
            uncensoredDescriptor: uncensoredDescriptor,
            uncensoredInstalled: uncensoredInstalled,
            supportsSaveEditor: supportsSaveEditor,
            multiInstanceCatalogID: multiInstanceID,
            sameGameInstances: matchingInstances,
            instanceSummaries: summaries,
            suggestedNewDirName: suggestedName,
            saveDirectoryName: saveDirName,
            savesDirectory: savesDir,
            selectedCustomFont: selectedCustomFont
        )
    }

    static func loadCloneCapabilities(sourceID: String, sourceURL: URL, cachedHasMod: Bool?) -> GameDetailCloneCapabilities {
        let hasMod = cachedHasMod ?? ModOverlay.detectInstalledMod(sourceURL)
        let canRestore = hasMod && ModOverlay.canCloneCleanVanilla(sourceURL)
        return GameDetailCloneCapabilities(sourceID: sourceID, hasMod: hasMod, canRestoreVanilla: canRestore)
    }
}

struct GameDetailView: View {
    let game: Game
    @ObservedObject var library: GameLibrary
    let download: OnlineGameDownloadModel
    let catalog: OnlineGame?
    let installations: [Game]
    @Binding var selectedID: String?
    @Environment(\.dismiss) private var dismiss
    @HubLocalizedText private var localized
    @ObservedObject private var queue = DownloadQueue.shared
    @State private var destination: Destination?
    @State private var deleting = false
    @State private var switchingInstance = false
    @State private var creatingInstance = false
    @State private var newDirName = ""
    @State private var cloneSourceID = ""
    @State private var cleanVanilla = true
    @State private var createError: String?
    @State private var diskState: GameDetailDiskState?
    @State private var reloadToken = 0
    @State private var cloneCapabilities: GameDetailCloneCapabilities?
    @AppStorage(OnlineInstall.storageKey) private var onlineInstall = false
    @AppStorage(HubFavorites.idsStorageKey) private var favoriteIDsRaw = ""

    private var currentGame: Game {
        let targetPath = game.url.standardizedFileURL.path
        return library.games.first(where: { $0.url.standardizedFileURL.path == targetPath })
            ?? library.games.first(where: { $0.id == game.id })
            ?? game
    }

    private var activeDiskState: GameDetailDiskState? {
        guard let diskState, diskState.matchesGame(currentGame) else { return nil }
        return diskState
    }

    private func bootMatchedDiskState(for active: Game, bootEntry: String) -> GameDetailDiskState? {
        guard let diskState, diskState.matches(game: active, bootEntry: bootEntry) else { return nil }
        return diskState
    }

    private func favoriteKey(for active: Game) -> String {
        HubFavorites.key(catalog: catalog, game: active)
    }

    private var activeMultiInstanceCatalogID: String? {
        activeDiskState?.multiInstanceCatalogID
    }

    private var sameGameInstances: [Game] {
        activeDiskState?.sameGameInstances ?? []
    }

    private enum Destination: Identifiable {
        case saves(saveDirectoryName: String, savesDirectory: URL)
        case upscaling
        case customFonts
        case gamepad
        case touchGuide
        case mods(ModGameDescriptor)
        case uncensored(UncensoredGameDescriptor)
        case editor(savesDirectory: URL)
        case manual(HubToolFiles.Manual)
        case officialStores(gameID: String?, title: String)

        var id: String {
            switch self {
            case .saves(let name, let directory): return "saves:\(name):\(directory.path)"
            case .upscaling: return "upscaling"
            case .customFonts: return "customFonts"
            case .gamepad: return "gamepad"
            case .touchGuide: return "touchGuide"
            case .mods(let descriptor): return "mods:\(descriptor.id)"
            case .uncensored(let descriptor): return "uncensored:\(descriptor.id)"
            case .editor(let directory): return "editor:\(directory.path)"
            case .manual(let manual): return "manual:\(manual.index.path)"
            case .officialStores(let gameID, let title): return "officialStores:\(gameID ?? ""):\(title)"
            }
        }
    }

    private var detailTaskKey: GameDetailTaskKey {
        let active = currentGame
        return GameDetailTaskKey(
            gameID: active.id,
            gameURL: active.url,
            bootEntry: library.bootEntry(for: active),
            gameIDs: library.games.map(\.id),
            installationIDs: installations.map(\.id),
            reloadToken: reloadToken
        )
    }

    private func engineBadgeTone(_ engine: GameEngine) -> HubBadge.Tone {
        switch engine {
        case .system4: return .engineSystem4
        case .system3: return .engineSystem35
        case .legacySystem3: return .engineSystem13
        }
    }

    var body: some View {
        let active = currentGame
        let activeBootEntry = library.bootEntry(for: active)
        let state = activeDiskState
        let bootMatchedState = bootMatchedDiskState(for: active, bootEntry: activeBootEntry)
        let isMultiInstance = state?.multiInstanceCatalogID != nil
        let hasChinese = onlineInstall ? OnlineGame.hasChinese(for: active) : false
        let manual = state?.manual
        let activeFavoriteKey = favoriteKey(for: active)
        let activeCatalog = catalog ?? OnlineGame.catalogEntry(for: active)
        let officialStoreGameID = activeCatalog?.id ?? active.artworkKey
        let officialStoreTitle = catalog?.displayTitle(in: localized.language) ?? OnlineGame.displayTitle(for: active, in: localized.language)
        let legacyAliases = HubFavorites.legacyLocalKeys(
            catalog: activeCatalog,
            installations: installations.isEmpty ? [active] : installations
        )
        let isFavorite = HubFavorites.contains(activeFavoriteKey, aliases: legacyAliases, in: favoriteIDsRaw)
        let activeSummary = state?.instanceSummaries[active.id]
        ScrollView {
            VStack(alignment: .leading, spacing: 24) {
                VStack(spacing: 16) {
                    GameArtwork(game: active, catalogID: catalog?.artwork, size: 100)
                    Text(catalog?.displayTitle(in: localized.language) ?? OnlineGame.displayTitle(for: active, in: localized.language))
                        .font(.title2.bold()).multilineTextAlignment(.center)
                    HStack(spacing: 8) {
                        HubBadge(title: "已安装", success: true)
                        if onlineInstall {
                            HubBadge(title: OnlineGame.chineseBadgeKey(hasChinese: hasChinese), tone: hasChinese ? .primary : .warning)
                        }
                        HubBadge(title: active.engine.rawValue, tone: engineBadgeTone(active.engine))
                    }
                    Button { library.launch(active) } label: {
                        Label("开始游戏", systemImage: "play.fill")
                    }.buttonStyle(HubPrimaryButton()).disabled((queue.containsTarget(active.url) || library.macRunningGamePaths.contains(MacPaths.identity(active.url)))).padding(.top, 8)
                    bootEntryPicker(for: active, entries: state?.bootEntries ?? [])
                    textEncodingPicker(for: active)
                }.frame(maxWidth: .infinity).modifier(HubCard())

                VStack(alignment: .leading, spacing: 12) {
                    HStack {
                        Label("本机游戏目录", systemImage: "folder").font(.subheadline.bold())
                        Spacer()
                        if isMultiInstance, let activeSummary {
                            HubBadge(title: activeSummary.statusBadge, tone: activeSummary.hasMod ? .primary : .neutral)
                        }
                    }
                    Text(active.name).foregroundColor(HubTheme.text).textSelection(.enabled)
                    if isMultiInstance {
                        HStack(spacing: 10) {
                            Button {
                                switchingInstance = true
                            } label: {
                                Label("切换目录", systemImage: "arrow.left.arrow.right")
                                    .font(.subheadline.weight(.semibold))
                                    .frame(maxWidth: .infinity, minHeight: 40)
                                    .foregroundColor(HubTheme.primary)
                                    .background(HubTheme.variant)
                                    .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
                            }
                            .buttonStyle(.plain)

                            Button {
                                prepareCreateInstanceSheet()
                            } label: {
                                Label("新建目录", systemImage: "folder.badge.plus")
                                    .font(.subheadline.weight(.semibold))
                                    .frame(maxWidth: .infinity, minHeight: 40)
                                    .foregroundColor(HubTheme.primary)
                                    .background(HubTheme.variant)
                                    .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
                            }
                            .buttonStyle(.plain)
                        }
                        .padding(.top, 2)
                    } else if installations.count > 1 {
                        Menu {
                            Picker("切换目录", selection: Binding(
                                get: { active.id }, set: { selectedID = $0 }
                            )) {
                                ForEach(installations) { installation in
                                    Text(installationLabel(installation)).tag(installation.id)
                                }
                            }
                        } label: {
                            Label("切换目录", systemImage: "arrow.left.arrow.right")
                        }
                    }
                }.frame(maxWidth: .infinity, alignment: .leading).modifier(HubCard())

                VStack(alignment: .leading, spacing: 12) {
                    Text("游戏管理").font(.title3.bold())
                    VStack(spacing: 0) {
                        action("支持正版", "bag.fill", .officialStores(gameID: officialStoreGameID, title: officialStoreTitle))
                    }.modifier(HubCard())
                    VStack(spacing: 0) {
                        if let catalog, onlineInstall {
                            NavigationLink {
                                OnlineGameDetailView(game: catalog, library: library, download: download)
                            } label: {
                                HubActionLabel(title: "在线下载", symbol: "arrow.down.circle")
                            }.buttonStyle(.plain)
                            Divider()
                        }
                        Button {
                            guard library.macRunningGamePaths.isEmpty, let resolved = bootMatchedState else { return }
                            destination = .saves(
                                saveDirectoryName: MacPaths.saveSyncName(game: active, name: resolved.saveDirectoryName, bootEntry: activeBootEntry),
                                savesDirectory: resolved.savesDirectory
                            )
                        } label: {
                            HubActionLabel(title: "存档管理", symbol: "externaldrive")
                        }
                        .buttonStyle(.plain)
                        .disabled(bootMatchedState == nil || !library.macRunningGamePaths.isEmpty)
                        .opacity((bootMatchedState == nil || !library.macRunningGamePaths.isEmpty) ? 0.5 : 1)
                        if active.engine != .legacySystem3 {
                            Divider()
                            customFontsActionRow(selectedName: state?.selectedCustomFont)
                        }
                        if let descriptor = state?.modDescriptor {
                            Divider()
                            action(descriptor.isCnPatch ? "汉化补丁" : "MOD 管理", "shippingbox", .mods(descriptor))
                        }
                        if let unc = state?.uncensoredDescriptor, onlineInstall || state?.uncensoredInstalled == true {
                            Divider()
                            action(state?.uncensoredInstalled == true ? "无码补丁 · 已安装" : "无码补丁", "sparkles", .uncensored(unc))
                        }
                    }.modifier(HubCard())
                    VStack(spacing: 0) {
                        upscalingActionRow(for: active)
                        if active.engine != .legacySystem3 {
                            Divider()
                            action("手柄设置", "gamecontroller", .gamepad)
                        }
#if !os(macOS)
                        Divider()
                        action("触屏操作说明", "hand.tap", .touchGuide)
#endif
                        if state?.supportsSaveEditor == true {
                            Divider()
                            Button {
                                guard library.macRunningGamePaths.isEmpty, let resolved = bootMatchedState else { return }
                                destination = .editor(savesDirectory: resolved.savesDirectory)
                            } label: {
                                HubActionLabel(title: "修改存档", symbol: "slider.horizontal.3")
                            }
                            .buttonStyle(.plain)
                            .disabled(bootMatchedState == nil || !library.macRunningGamePaths.isEmpty)
                            .opacity((bootMatchedState == nil || !library.macRunningGamePaths.isEmpty) ? 0.5 : 1)
                        }
                        if let manual {
                            Divider()
                            action("游戏说明书", "book", .manual(manual))
                        }
                    }.modifier(HubCard())
                }

                if active.engine == .system4 || active.engine == .system3 {
                    VStack(alignment: .leading, spacing: 8) {
                        Text("显示").font(.title3.bold())
                        VStack(spacing: 0) {
                            GameDisplayScaleRows(gameID: active.id, includeScrollbar: active.engine == .system4)
                        }.modifier(HubCard())
                    }
                }

                HStack(spacing: 12) {
                    Button {
                        favoriteIDsRaw = HubFavorites.toggled(activeFavoriteKey, aliases: legacyAliases, in: favoriteIDsRaw)
                    } label: {
                        Label(localized(isFavorite ? "取消收藏" : "收藏"), systemImage: isFavorite ? "star.fill" : "star")
                            .font(.subheadline.weight(.semibold))
                            .frame(maxWidth: .infinity, minHeight: 48)
                            .foregroundColor(isFavorite ? .orange : HubTheme.primary)
                            .background(HubTheme.surface)
                            .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
                    }
                    .buttonStyle(.plain)

                    Button(role: .destructive) { if !(queue.containsTarget(active.url) || library.macRunningGamePaths.contains(MacPaths.identity(active.url))) { deleting = true } } label: {
                        Label("删除游戏", systemImage: "trash").opacity((queue.containsTarget(active.url) || library.macRunningGamePaths.contains(MacPaths.identity(active.url))) ? 0.35 : 1)
                            .font(.subheadline.weight(.semibold))
                            .frame(maxWidth: .infinity, minHeight: 48)
                            .background(HubTheme.surface)
                            .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
                    }.disabled((queue.containsTarget(active.url) || library.macRunningGamePaths.contains(MacPaths.identity(active.url))))
                }
            }.padding(20).frame(maxWidth: 700).frame(maxWidth: .infinity)
        }
        .background(HubTheme.background.ignoresSafeArea())
        .navigationTitle(hubText("游戏详情"))
        .disabled(library.launching || library.importing)
        .overlay {
            if library.importing {
                ZStack {
                    Color.black.opacity(0.25).ignoresSafeArea()
                    VStack(spacing: 16) {
                        ProgressView().scaleEffect(1.2)
                        Text(library.importProgress.isEmpty ? localized("正在处理…") : library.importProgress)
                            .font(.subheadline).foregroundColor(HubTheme.text)
                            .multilineTextAlignment(.center)
                    }
                    .padding(24).frame(maxWidth: 300)
                    .background(HubTheme.surface)
                    .clipShape(RoundedRectangle(cornerRadius: 20, style: .continuous))
                }
            }
        }
        .onChange(of: library.launching) { launching in
            if !launching { dismiss() }
        }
        .onAppear {
            let resolvedCatalog = catalog ?? OnlineGame.catalogEntry(for: active)
            let migrated = HubFavorites.migrated(
                favoriteIDsRaw,
                catalog: resolvedCatalog,
                installations: installations.isEmpty ? [active] : installations
            )
            if migrated != favoriteIDsRaw {
                favoriteIDsRaw = migrated
            }
        }
        .task(id: detailTaskKey) {
            let target = currentGame
            let targetBootEntry = library.bootEntry(for: target)
            let allGames = library.games
            let currentInstallations = installations
            let lib = library
            let loaded = await Task.detached(priority: .userInitiated) {
                GameDetailLoader.load(
                    target: target,
                    bootEntry: targetBootEntry,
                    allGames: allGames,
                    installations: currentInstallations,
                    library: lib
                )
            }.value
            guard !Task.isCancelled,
                  currentGame.id == target.id,
                  currentGame.url == target.url,
                  library.bootEntry(for: currentGame) == targetBootEntry else { return }
            diskState = loaded
        }
        .confirmationDialog("选择游戏目录", isPresented: $switchingInstance, titleVisibility: .visible) {
            ForEach(sameGameInstances) { instance in
                Button(instance.id == active.id ? "✓ \(instanceLabel(instance))" : instanceLabel(instance)) {
                    selectedID = instance.id
                }
            }
            Button("新建目录") {
                DispatchQueue.main.async { prepareCreateInstanceSheet() }
            }
            Button("取消", role: .cancel) {}
        }
        .sheet(isPresented: $creatingInstance) {
            createInstanceSheet
                .modifier(HubAppearanceModifier())
        }
        .sheet(item: $destination, onDismiss: {
            library.refreshAsync()
            reloadToken += 1
        }) { target in
            Group {
                switch target {
                case .saves(let saveDirectoryName, let savesDirectory):
                    SaveManagerView(game: active, saveDirectoryName: saveDirectoryName, directoryURL: savesDirectory)
                case .upscaling:
                    GameUpscalingSettingsView(game: active, library: library)
                case .customFonts:
                    CustomFontSettingsView(game: active, documents: library.documentsDirectory)
                case .gamepad:
                    GamepadEditor(game: active.id, allowsPhysicalMapping: active.engine != .legacySystem3)
                case .touchGuide:
                    NavigationStack {
                        TouchControlsGuideView(initialEngine: TouchGuideEngine.from(active.engine)) {
                            destination = nil
                        }
                    }
                case .editor(let savesDirectory):
                    SaveEditorView(game: active, directory: savesDirectory)
                case .manual(let manual):
                    HubManualView(manual: manual)
                case .mods(let descriptor):
                    ModManagerView(game: active, descriptor: descriptor, library: library)
                case .uncensored(let unc):
                    UncensoredPatchView(game: active, descriptor: unc, library: library)
                case .officialStores(let gameID, let title):
                    OfficialStoreSheet(gameID: gameID, title: title)
                }
            }.modifier(HubAppearanceModifier())
        }
        .alert("删除游戏？", isPresented: $deleting) {
            Button("取消", role: .cancel) {}
            Button("删除", role: .destructive) {
                let deletedID = active.id
                library.delete(active)
                if !library.games.contains(where: { $0.id == deletedID }) { selectedID = nil }
            }
        } message: { Text("将删除游戏文件夹，存档不会被删除。") }
    }

    @ViewBuilder
    private func bootEntryPicker(for game: Game, entries: [String]) -> some View {
        if !entries.isEmpty {
            Picker("启动入口", selection: Binding(
                get: {
                    let selected = library.bootEntry(for: game)
                    return entries.contains(selected) ? selected : ""
                },
                set: { library.setBootEntry($0, for: game) }
            )) {
                Text("默认启动入口").tag("")
                ForEach(entries, id: \.self) { entry in
                    Text(verbatim: entry).tag(entry)
                }
            }
            .pickerStyle(.menu)
        }
    }

    @ViewBuilder
    private func textEncodingPicker(for game: Game) -> some View {
        if game.engine != .legacySystem3 {
            HStack(spacing: 10) {
                Label("文字编码", systemImage: "globe")
                    .font(.subheadline)
                    .foregroundColor(HubTheme.text)
                    .lineLimit(1)
                Spacer()
                Menu {
                    Picker("文字编码", selection: Binding(
                        get: { library.textEncoding(for: game) },
                        set: { library.setTextEncoding($0, for: game) }
                    )) {
                        ForEach(GameLibrary.GameTextEncoding.allCases) { option in
                            Text(localized(option.labelKey)).tag(option)
                        }
                    }
                } label: {
                    Text(localized(library.textEncoding(for: game).labelKey))
                        .font(.subheadline.weight(.semibold))
                        .lineLimit(1)
                        .padding(.horizontal, 12)
                        .padding(.vertical, 6)
                        .foregroundColor(HubTheme.primary)
                        .background(HubTheme.variant)
                        .clipShape(Capsule())
                }
            }
            .padding(.top, 4)
        }
    }

    private func upscalingActionRow(for game: Game) -> some View {
        let cfg = library.upscalingConfig(for: game)
        let summary = cfg.shortSummary { localized($0) }
        return Button {
            destination = .upscaling
        } label: {
            HStack(spacing: 14) {
                Image(systemName: "sparkles").font(.system(size: 18, weight: .medium))
                    .foregroundColor(HubTheme.primary)
                    .frame(width: 42, height: 42).background(HubTheme.variant)
                    .clipShape(RoundedRectangle(cornerRadius: 12))
                Text(LocalizedStringKey("画面超分"))
                    .font(.body.weight(.semibold))
                    .foregroundColor(HubTheme.text)
                Spacer(minLength: 8)
                Text(verbatim: summary)
                    .font(.caption.weight(.medium))
                    .lineLimit(1)
                    .padding(.horizontal, 9).padding(.vertical, 4)
                    .foregroundColor(cfg.mode == .standard ? HubTheme.secondary : HubTheme.primaryChip)
                    .background(cfg.mode == .standard ? HubTheme.variant : HubTheme.primaryChipBackground)
                    .clipShape(Capsule())
                Image(systemName: "chevron.right").font(.caption.weight(.semibold)).foregroundColor(HubTheme.secondary)
            }.padding(.vertical, 7).contentShape(Rectangle())
        }.buttonStyle(.plain)
    }

    private func customFontsActionRow(selectedName: String?) -> some View {
        let isCustom = selectedName != nil
        let label = selectedName ?? localized("默认字体")
        return Button {
            destination = .customFonts
        } label: {
            HStack(spacing: 14) {
                Image(systemName: "textformat").font(.system(size: 18, weight: .medium))
                    .foregroundColor(HubTheme.primary)
                    .frame(width: 42, height: 42).background(HubTheme.variant)
                    .clipShape(RoundedRectangle(cornerRadius: 12))
                Text(LocalizedStringKey("字体设置"))
                    .font(.body.weight(.semibold))
                    .foregroundColor(HubTheme.text)
                Spacer(minLength: 8)
                Text(verbatim: label)
                    .font(.caption.weight(.medium))
                    .lineLimit(1)
                    .padding(.horizontal, 9).padding(.vertical, 4)
                    .foregroundColor(isCustom ? HubTheme.primaryChip : HubTheme.secondary)
                    .background(isCustom ? HubTheme.primaryChipBackground : HubTheme.variant)
                    .clipShape(Capsule())
                Image(systemName: "chevron.right").font(.caption.weight(.semibold)).foregroundColor(HubTheme.secondary)
            }.padding(.vertical, 7).contentShape(Rectangle())
        }.buttonStyle(.plain)
    }

    private func instanceStatusBadge(_ item: Game) -> String {
        activeDiskState?.instanceSummaries[item.id]?.statusBadge ?? "原版"
    }

    private func instanceLabel(_ item: Game) -> String {
        let badge = instanceStatusBadge(item)
        let displayBadge = badge == "原版" ? localized("原版") : badge
        return "\(item.id) · \(displayBadge)"
    }

    private func prepareCreateInstanceSheet() {
        let instances = sameGameInstances
        guard !instances.isEmpty else { return }
        let summaries = activeDiskState?.instanceSummaries ?? [:]
        let defaultSource = instances.first(where: { summaries[$0.id]?.hasMod != true }) ?? currentGame
        let basePrefix = activeMultiInstanceCatalogID == "sengokurance" ? "SengokuRance" : "Rance10"
        cloneSourceID = defaultSource.id
        cloneCapabilities = nil
        newDirName = activeDiskState?.suggestedNewDirName ?? "\(basePrefix)-1"
        cleanVanilla = true
        createError = nil
        creatingInstance = true
    }

    private var selectedCloneSource: Game {
        sameGameInstances.first(where: { $0.id == cloneSourceID }) ?? currentGame
    }

    private var createInstanceSheet: some View {
        let instances = sameGameInstances
        let source = selectedCloneSource
        let isSengokuRance = activeMultiInstanceCatalogID == "sengokurance"
        let resolvedCaps = cloneCapabilities?.sourceID == source.id ? cloneCapabilities : nil
        let sourceHasMod = resolvedCaps?.hasMod ?? (activeDiskState?.instanceSummaries[source.id]?.hasMod ?? false)
        let canRestoreVanilla = resolvedCaps?.canRestoreVanilla ?? false
        let willBeVanilla = !sourceHasMod || (canRestoreVanilla && cleanVanilla)
        return NavigationStack {
            Form {
                Section(header: Text("目录名称")) {
                    TextField(
                        localized(isSengokuRance ? "例如：SengokuRance-原版、SengokuRance-大战兰" : "例如：Rance10-原版、Rance10-日不落"),
                        text: $newDirName
                    )
                        .disableAutocorrection(true)

                    if let err = createError {
                        Text(err).font(.footnote).foregroundColor(.red)
                    }
                }
                if instances.count > 1 {
                    Section(header: Text("基于现有目录")) {
                        Picker("来源目录", selection: $cloneSourceID) {
                            ForEach(instances) { item in
                                Text(instanceLabel(item)).tag(item.id)
                            }
                        }
                        .onChange(of: cloneSourceID) { _ in
                            cleanVanilla = true
                        }
                    }
                }
                if canRestoreVanilla {
                    Section {
                        Toggle("去除 MOD，创建为纯净原版（推荐）", isOn: $cleanVanilla)
                    }
                }
                Section {
                    Text(
                        willBeVanilla
                            ? localized("将基于「%@」创建独立原版目录，用于原版游玩或安装其他版本 MOD。不同目录的存档与 MOD 互不影响。", source.name)
                            : (!canRestoreVanilla && sourceHasMod
                                ? localized("当前目录为整合包且无原版备份，将完整复制其游戏文件作为新目录。不同目录的存档互不影响。")
                                : localized("将复制「%@」的当前游戏文件（含已安装 MOD）作为新目录。不同目录的存档与 MOD 互不影响。", source.name))
                    )
                    .font(.footnote)
                    .foregroundColor(HubTheme.secondary)
                }
            }
            .navigationTitle(localized(isSengokuRance ? "新建战国兰斯目录" : "新建兰斯10目录"))

            .task(id: source.id) {
                let targetID = source.id
                let targetURL = source.url
                let cachedHasMod = activeDiskState?.instanceSummaries[targetID]?.hasMod
                let caps = await Task.detached(priority: .userInitiated) {
                    GameDetailLoader.loadCloneCapabilities(
                        sourceID: targetID,
                        sourceURL: targetURL,
                        cachedHasMod: cachedHasMod
                    )
                }.value
                guard !Task.isCancelled, selectedCloneSource.id == targetID else { return }
                cloneCapabilities = caps
            }
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("取消") { creatingInstance = false }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("创建") {
                        switch library.validateNewDirectoryName(newDirName) {
                        case .invalid(let reason):
                            createError = reason
                        case .valid(let sanitized):
                            createError = nil
                            creatingInstance = false
                            let shouldClean = canRestoreVanilla && cleanVanilla
                            let transform: ((URL) throws -> Void)? = shouldClean ? { stage in
                                if ModOverlay.canCloneCleanVanilla(stage) {
                                    try ModOverlay.restoreVanilla(stage)
                                }
                            } : nil
                            library.cloneDirectory(from: source, named: sanitized, transformStage: transform) { created in
                                if let created {
                                    selectedID = created.id
                                }
                            }
                        }
                    }
                    .disabled(resolvedCaps == nil)
                }
            }
        }
    }

    private func installationLabel(_ game: Game) -> String {
        activeDiskState?.instanceSummaries[game.id]?.installationLabel ?? game.id
    }

    private func action(_ title: String, _ symbol: String, _ target: Destination) -> some View {
        Button { destination = target } label: {
            HubActionLabel(title: title, symbol: symbol)
        }.buttonStyle(.plain)
    }
}

struct OfficialStoreSheet: View {
    let gameID: String?
    let title: String
    @Environment(\.dismiss) private var dismiss
    @Environment(\.openURL) private var openURL
    @Environment(\.locale) private var locale
    @Environment(\.hubThemeRevision) private var themeRevision

    private var links: [OfficialStoreLink] {
        OfficialStoreCatalog.links(for: gameID)
    }

    var body: some View {
        let _ = themeRevision
        NavigationStack {
            List {
                Section {
                    HStack(spacing: 14) {
                        Image(systemName: "bag.fill").font(.title2)
                            .foregroundColor(HubTheme.primary)
                            .frame(width: 48, height: 48)
                            .background(HubTheme.variant)
                            .clipShape(RoundedRectangle(cornerRadius: 14))
                        VStack(alignment: .leading, spacing: 4) {
                            Text(verbatim: title)
                                .font(.headline)
                                .foregroundColor(HubTheme.text)
                            Text("选择正版商店前往购买或访问官方页面")
                                .font(.subheadline)
                                .foregroundColor(HubTheme.secondary)
                                .fixedSize(horizontal: false, vertical: true)
                        }
                        Spacer(minLength: 0)
                    }
                    .padding(.vertical, 6)
                }.listRowBackground(HubTheme.surface)

                Section {
                    ForEach(links) { link in
                        Button {
                            if let url = URL(string: link.url) {
                                openURL(url)
                            }
                        } label: {
                            HStack(spacing: 12) {
                                VStack(alignment: .leading, spacing: 3) {
                                    Text(verbatim: link.displayName(locale: locale))
                                        .font(.body.weight(.semibold))
                                        .foregroundColor(HubTheme.text)
                                    Text(verbatim: link.host)
                                        .font(.caption)
                                        .foregroundColor(HubTheme.secondary)
                                }
                                Spacer(minLength: 8)
                                Image(systemName: "arrow.up.right")
                                    .font(.caption.weight(.semibold))
                                    .foregroundColor(HubTheme.secondary)
                            }
                            .padding(.vertical, 4)
                            .contentShape(Rectangle())
                        }
                        .buttonStyle(.plain)
                    }
                }.listRowBackground(HubTheme.surface)
            }
            .listStyle(.inset)
            .modifier(HubListStyle())
            .navigationTitle(hubText("支持正版"))

            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("关闭") { dismiss() }
                }
            }
        }

        #if os(macOS)
        .frame(minWidth: 420, idealWidth: 480, minHeight: 300, idealHeight: 420)
        #endif
    }
}
