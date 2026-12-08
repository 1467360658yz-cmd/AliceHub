// Adapted from ios/App/GameDetailView.swift by macos/Scripts/port-pages.py
import SwiftUI

struct GameDetailView: View {
    let game: Game
    @ObservedObject var library: GameLibrary
    @ObservedObject var download: OnlineGameDownloadModel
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
    @State private var modDescriptor: ModGameDescriptor?
    @State private var uncensoredDescriptor: UncensoredGameDescriptor?
    @State private var uncensoredInstalled = false
    @AppStorage(OnlineInstall.storageKey) private var onlineInstall = false
    @AppStorage(HubFavorites.idsStorageKey) private var favoriteIDsRaw = ""
    @State private var supportsSaveEditor = false
    @State private var loadedCapabilities = false

    private var currentGame: Game {
        library.games.first(where: { $0.id == game.id }) ?? game
    }

    private func favoriteKey(for active: Game) -> String {
        HubFavorites.key(catalog: catalog, game: active)
    }

    private static let multiInstanceCatalogIDs: Set<String> = ["rance10", "sengokurance"]

    private func multiInstanceCatalogID(for item: Game) -> String? {
        let id = ModGameDescriptor.classifyGameRootDir(item.url)?.id
            ?? OnlineGame.catalogEntry(for: item)?.id
            ?? item.artworkKey
        guard let id, Self.multiInstanceCatalogIDs.contains(id) else { return nil }
        return id
    }

    private var activeMultiInstanceCatalogID: String? {
        multiInstanceCatalogID(for: currentGame)
    }

    private var sameGameInstances: [Game] {
        guard let catalogID = activeMultiInstanceCatalogID else { return [] }
        return library.games.filter { multiInstanceCatalogID(for: $0) == catalogID }
    }

    private enum Destination: String, Identifiable {
        case saves, gamepad, touchGuide, mods, uncensored, editor, manual
        var id: String { rawValue }
    }

    var body: some View {
        let active = currentGame
        let isMultiInstance = multiInstanceCatalogID(for: active) != nil
        let hasChinese = OnlineGame.hasChinese(for: active)
        let manual = HubToolFiles.manual(in: active.url)
        let activeFavoriteKey = favoriteKey(for: active)
        let activeCatalog = catalog ?? OnlineGame.catalogEntry(for: active)
        let legacyAliases = HubFavorites.legacyLocalKeys(
            catalog: activeCatalog,
            installations: installations.isEmpty ? [active] : installations
        )
        let isFavorite = HubFavorites.contains(activeFavoriteKey, aliases: legacyAliases, in: favoriteIDsRaw)
        ScrollView {
            VStack(alignment: .leading, spacing: 24) {
                VStack(spacing: 16) {
                    GameArtwork(game: active, catalogID: catalog?.artwork, size: 100)
                    Text(catalog?.displayTitle(in: localized.language) ?? OnlineGame.displayTitle(for: active, in: localized.language))
                        .font(.title2.bold()).multilineTextAlignment(.center)
                    HStack(spacing: 8) {
                        HubBadge(title: "已安装", success: true)
                        HubBadge(title: OnlineGame.chineseBadgeKey(hasChinese: hasChinese), tone: hasChinese ? .primary : .warning)
                        HubBadge(title: active.engine.rawValue)
                    }
                    Button { library.launch(active) } label: {
                        Label("开始游戏", systemImage: "play.fill")
                    }.buttonStyle(HubPrimaryButton()).disabled((queue.containsTarget(active.url) || library.macRunningGamePaths.contains(active.url.standardizedFileURL.path))).padding(.top, 8)
                    bootEntryPicker(for: active)
                    textEncodingPicker(for: active)
                }.frame(maxWidth: .infinity).modifier(HubCard())

                VStack(alignment: .leading, spacing: 12) {
                    HStack {
                        Label("本机游戏目录", systemImage: "folder").font(.subheadline.bold())
                        Spacer()
                        if isMultiInstance {
                            HubBadge(title: instanceStatusBadge(active), tone: ModOverlay.detectInstalledMod(active.url) ? .primary : .neutral)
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

                Text("游戏管理").font(.title3.bold())
                VStack(spacing: 0) {
                    if let catalog, onlineInstall {
                        NavigationLink {
                            OnlineGameDetailView(game: catalog, library: library, download: download)
                        } label: {
                            HubActionLabel(title: "在线下载", symbol: "arrow.down.circle")
                        }.buttonStyle(.plain)
                        Divider()
                    }
                    action("存档管理", "externaldrive", .saves).disabled(library.macRunningGamePaths.contains(active.url.standardizedFileURL.path))
                    Divider()
                    if let descriptor = modDescriptor {
                        action(descriptor.isCnPatch ? "汉化补丁" : "MOD 管理", "shippingbox", .mods)
                        Divider()
                    }
                    if uncensoredDescriptor != nil && (onlineInstall || uncensoredInstalled) {
                        action(uncensoredInstalled ? "无码补丁 · 已安装" : "无码补丁", "sparkles", .uncensored)
                        Divider()
                    }
                    if active.engine != .legacySystem3 {
                        action("手柄设置", "gamecontroller", .gamepad)
                        Divider()
                    }
                    action("触屏操作说明", "hand.tap", .touchGuide)
                    if supportsSaveEditor {
                        Divider()
                        action("修改存档", "slider.horizontal.3", .editor).disabled(library.macRunningGamePaths.contains(active.url.standardizedFileURL.path))
                    }
                    if manual != nil {
                        Divider()
                        action("游戏说明书", "book", .manual)
                    }
                }.modifier(HubCard())

                if active.engine == .system4 {
                    VStack(alignment: .leading, spacing: 8) {
                        Text("显示").font(.title3.bold())
                        VStack(spacing: 0) {
                            GameDisplayScaleRows(gameID: active.id)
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

                    Button(role: .destructive) { if !(queue.containsTarget(active.url) || library.macRunningGamePaths.contains(active.url.standardizedFileURL.path)) { deleting = true } } label: {
                        Label("删除游戏", systemImage: "trash").opacity((queue.containsTarget(active.url) || library.macRunningGamePaths.contains(active.url.standardizedFileURL.path)) ? 0.35 : 1)
                            .font(.subheadline.weight(.semibold))
                            .frame(maxWidth: .infinity, minHeight: 48)
                            .background(HubTheme.surface)
                            .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
                    }.disabled((queue.containsTarget(active.url) || library.macRunningGamePaths.contains(active.url.standardizedFileURL.path)))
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
            if !loadedCapabilities {
                loadedCapabilities = true
                reloadCapabilities(for: active)
            } else {
                uncensoredInstalled = UncensoredPatchStore.isInstalled(active.url)
            }
        }
        .confirmationDialog("选择游戏目录", isPresented: $switchingInstance, titleVisibility: .visible) {
            ForEach(sameGameInstances) { instance in
                Button(instance.id == active.id ? "✓ \(instanceLabel(instance))" : instanceLabel(instance)) {
                    selectedID = instance.id
                }
            }
            Button("新建目录") {
                prepareCreateInstanceSheet()
            }
            Button("取消", role: .cancel) {}
        }
        .sheet(isPresented: $creatingInstance) {
            createInstanceSheet
                .modifier(HubAppearanceModifier())
        }
        .sheet(item: $destination, onDismiss: {
            library.refresh()
            reloadCapabilities(for: currentGame)
        }) { target in
            Group {
                switch target {
                case .saves: SaveManagerView(game: active, saveDirectoryName: library.saveDirectoryName(for: active))
                case .gamepad: GamepadEditor(game: active.id, allowsPhysicalMapping: active.engine == .system4)
                case .touchGuide:
                    NavigationStack {
                        TouchControlsGuideView(initialEngine: TouchGuideEngine.from(active.engine)) {
                            destination = nil
                        }
                    }
                case .editor: SaveEditorView(game: active, directory: library.savesDirectory(for: active))
                case .manual:
                    if let manual { HubManualView(manual: manual) }
                case .mods:
                    if let descriptor = modDescriptor ?? ModGameDescriptor.classifyDirectory(active.url) {
                        ModManagerView(game: active, descriptor: descriptor, library: library)
                    }
                case .uncensored:
                    if let unc = uncensoredDescriptor ?? UncensoredGameDescriptor.classifyDirectory(active.url) {
                        UncensoredPatchView(game: active, descriptor: unc, library: library)
                    }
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
    private func bootEntryPicker(for game: Game) -> some View {
        let entries = game.engine == .system4 ? GameLibrary.system4BootEntries(game.url) : []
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
                Label(localized(library.textEncoding(for: game).labelKey), systemImage: "globe")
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
                    Text("文字编码")
                        .font(.subheadline.weight(.semibold))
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

    private func reloadCapabilities(for target: Game) {
        modDescriptor = ModGameDescriptor.classifyDirectory(target.url)
        uncensoredDescriptor = UncensoredGameDescriptor.classifyDirectory(target.url)
        supportsSaveEditor = SaveEditorView.supports(target.url)
        uncensoredInstalled = UncensoredPatchStore.isInstalled(target.url)
    }

    private func instanceStatusBadge(_ item: Game) -> String {
        if ModOverlay.detectInstalledMod(item.url) {
            if let info = InstalledModInfo.readOrInfer(item.url) {
                if !info.group.isEmpty && info.group.caseInsensitiveCompare(info.version) != .orderedSame {
                    return "\(info.group) · \(info.version)"
                }
                return info.version
            }
            return "MOD"
        }
        return "原版"
    }

    private func instanceLabel(_ item: Game) -> String {
        let badge = instanceStatusBadge(item)
        let displayBadge = badge == "原版" ? localized("原版") : badge
        return "\(item.name) · \(displayBadge)"
    }

    private func prepareCreateInstanceSheet() {
        let instances = sameGameInstances
        guard !instances.isEmpty else { return }
        let defaultSource = instances.first(where: { !ModOverlay.detectInstalledMod($0.url) }) ?? currentGame
        let basePrefix = activeMultiInstanceCatalogID == "sengokurance" ? "SengokuRance" : "Rance10"
        cloneSourceID = defaultSource.id
        newDirName = library.suggestNextDirectoryName(basePrefix: basePrefix)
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
        let sourceHasMod = ModOverlay.detectInstalledMod(source.url)
        let canRestoreVanilla = sourceHasMod && ModOverlay.canCloneCleanVanilla(source.url)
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
                }
            }
        }
    }

    private func installationLabel(_ game: Game) -> String {
        guard let mod = InstalledModInfo.read(game.url) else { return game.name }
        let group = mod.kind != "cn_patch" && mod.group.caseInsensitiveCompare(mod.version) != .orderedSame
            ? mod.group : ""
        return [game.name, group, mod.version].filter { !$0.isEmpty }.joined(separator: " · ")
    }

    private func action(_ title: String, _ symbol: String, _ target: Destination) -> some View {
        Button { destination = target } label: {
            HubActionLabel(title: title, symbol: symbol)
        }.buttonStyle(.plain)
    }
}
