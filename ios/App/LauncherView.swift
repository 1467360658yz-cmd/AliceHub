import SwiftUI
import UniformTypeIdentifiers

struct LauncherView: View {
    @Binding var pendingOpenURL: URL?
    @StateObject private var library = GameLibrary()
    @StateObject private var onlineDownloadHost = OnlineDownloadHost()
    @StateObject private var listCache = LauncherListCache()

    private var onlineDownload: OnlineGameDownloadModel { onlineDownloadHost.model }

    init(pendingOpenURL: Binding<URL?> = .constant(nil)) {
        _pendingOpenURL = pendingOpenURL
    }
    @State private var importPresented = false
    @State private var folderPresented = false
    @State private var archivePresented = false
    @State private var settingsPresented = false
    @State private var reportPresented = false
    @State private var reportMessage: String?
    @State private var query = ""
    @State private var openedEntry: LibraryEntry?
    @AppStorage("gameSortMode") private var sortMode: LibrarySortMode = .catalog
    @AppStorage(OnlineInstall.storageKey) private var onlineInstall = false
    @AppStorage(UpdateCheck.storageKey) private var checkForUpdates = true
    @AppStorage(HubFavorites.idsStorageKey) private var favoriteIDsRaw = ""
    @AppStorage(LibraryHomeFilter.storageKey) private var defaultHomeFilterRaw = LibraryHomeFilter.all.rawValue
    @State private var activeFilter = LibraryHomeFilter.resolve(
        UserDefaults.standard.string(forKey: LibraryHomeFilter.storageKey)
    )
    @State private var didCheckForUpdates = false
    @State private var didActivateOnce = false
    @State private var availableRelease: UpdateCheck.ReleaseInfo?
    @State private var updateSheetRelease: UpdateCheck.ReleaseInfo?
#if DEBUG
    @State private var didAutoLaunch = false
#endif
    @Environment(\.scenePhase) private var scenePhase
    @HubLocalizedText private var localized

    var body: some View {
        let snapshot = listCache.snapshot(
            games: library.games,
            sortMode: sortMode,
            includeOnline: onlineInstall,
            language: localized.language,
            filter: activeFilter,
            favoriteIDsRaw: favoriteIDsRaw,
            query: query
        )
        let entries = snapshot.entries
        let showFavorites = snapshot.showFavorites
        let hasSearch = snapshot.hasSearch
        NavigationView {
            ScrollView {
                VStack(alignment: .leading, spacing: 24) {
                    if checkForUpdates, let release = availableRelease {
                        VStack(alignment: .leading, spacing: 8) {
                            Text(localized("AliceHub %@ 已发布。", release.tag)).font(.headline)
                            HStack {
                                Button("立即更新") { updateSheetRelease = release }
                                    .font(.subheadline.weight(.semibold))
                                Spacer()
                                Button("关闭") { availableRelease = nil }
                            }
                        }.padding(12).modifier(HubCard())
                    }
                    VStack(alignment: .leading, spacing: 12) {
                        searchField
                        categoryFilterStrip
                    }
                    if showFavorites {
                        HStack {
                            HStack(spacing: 6) {
                                Image(systemName: "star.fill").foregroundColor(.orange)
                                Text("我的收藏").font(.title3.bold())
                            }
                            Spacer()
                            sortMenu
                        }
                        gameGrid(snapshot.favorites)
                        if !snapshot.others.isEmpty {
                            Text("游戏库").font(.title3.bold())
                            gameGrid(snapshot.others)
                        }
                    } else {
                        HStack {
                            Text(localized(activeFilter == .all ? "游戏库" : activeFilter.title)).font(.title3.bold())
                            Spacer()
                            sortMenu
                        }
                        if entries.isEmpty {
                            emptyStateView(hasSearch: hasSearch)
                        } else {
                            gameGrid(entries)
                        }
                    }
                }
                .padding(20).frame(maxWidth: 1000).frame(maxWidth: .infinity)
            }
            .background(navigationHost)
            .background(HubTheme.background.ignoresSafeArea())
            .navigationTitle("AliceHub").navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .navigationBarTrailing) {
                    Button { settingsPresented = true } label: {
                        Image(systemName: "gearshape").frame(width: 32, height: 32)
                    }.accessibilityLabel("设置")
                }
            }
            .safeAreaInset(edge: .bottom) {
                LauncherImportButton(download: onlineDownload) { importPresented = true }
            }
            .disabled(library.importing || library.launching)
            .overlay { if library.importing || library.launching { progressOverlay } }
        }
        .navigationViewStyle(.stack)
        .task {
            guard !didCheckForUpdates else { return }
            didCheckForUpdates = true
            guard checkForUpdates else { return }
            if case .updateAvailable(let release) = await UpdateCheck.checkForUpdate(), checkForUpdates {
                availableRelease = release
            }
        }
        .onChange(of: checkForUpdates) { enabled in
            if !enabled { availableRelease = nil }
        }
        .onChange(of: defaultHomeFilterRaw) { raw in
            activeFilter = LibraryHomeFilter.resolve(raw)
        }
        .modifier(HubAppearanceModifier())
        .sheet(isPresented: $importPresented) {
            ImportGameView {
                importPresented = false
                DispatchQueue.main.async { folderPresented = true }
            } archive: {
                importPresented = false
                DispatchQueue.main.async { archivePresented = true }
            }
        }
        .sheet(isPresented: $settingsPresented) { HubSettingsView(games: library.gamesDirectory) }
        .sheet(item: $updateSheetRelease) { release in
            HubUpdateSheet(release: release).modifier(HubAppearanceModifier())
        }
        .sheet(isPresented: $reportPresented, onDismiss: { reportMessage = nil }) {
            NavigationView {
                HubErrorReportView(message: reportMessage)
                    .toolbar { ToolbarItem(placement: .confirmationAction) { Button("完成") { reportPresented = false } } }
            }.navigationViewStyle(.stack).modifier(HubAppearanceModifier())
        }
        .sheet(isPresented: $folderPresented) { FolderPicker { library.importFolder($0) } }
        .sheet(isPresented: $archivePresented) {
            FolderPicker(contentTypes: ArchivePicker.contentTypes) { library.importArchive($0) }
        }
        .onAppear {
            consumePendingOpenURL()
            migrateReclassifiedFavorites()
        }
        .onChange(of: library.games) { _ in migrateReclassifiedFavorites() }
        .onChange(of: pendingOpenURL) { _ in consumePendingOpenURL() }
        .alert("操作失败", isPresented: Binding(get: { library.error != nil }, set: { if !$0 { library.error = nil } })) {
            Button("错误报告") {
                reportMessage = library.error
                library.error = nil
                reportPresented = true
            }
            Button("好", role: .cancel) { library.error = nil }
        } message: { Text(library.error ?? "") }
        .onChange(of: scenePhase) { phase in
            guard phase == .active else { return }
            let isInitialActivation = !didActivateOnce
            didActivateOnce = true
            if OnlineInstall.enabled { onlineDownload.resumePaused(library: library) }
            library.refreshAsync(coalesceIfRunning: isInitialActivation) {
#if DEBUG
                let arguments = ProcessInfo.processInfo.arguments
                if !didAutoLaunch,
                   let index = arguments.firstIndex(of: "-autolaunch"), index + 1 < arguments.count,
                   let game = library.games.first(where: { $0.name == arguments[index + 1] }) {
                    didAutoLaunch = true
                    library.launch(game)
                }
#endif
            }
        }
    }

    private func consumePendingOpenURL() {
        guard let url = pendingOpenURL else { return }
        pendingOpenURL = nil
        if url.isFileURL && ArchiveExtractor.isSupportedArchiveName(url.lastPathComponent) {
            library.importArchive(url)
        }
    }

    private var searchField: some View {
        HStack(spacing: 10) {
            Image(systemName: "magnifyingglass").foregroundColor(HubTheme.secondary)
            TextField("搜索游戏", text: $query)
                .submitLabel(.search)
                .disableAutocorrection(true)
                .textInputAutocapitalization(.never)
            if !query.isEmpty {
                Button { query = "" } label: { Image(systemName: "xmark.circle.fill").foregroundColor(HubTheme.secondary) }
                    .accessibilityLabel("清除搜索").frame(minWidth: 32, minHeight: 32)
            }
        }.padding(.horizontal, 16).frame(minHeight: 52)
            .background(HubTheme.surface).clipShape(RoundedRectangle(cornerRadius: 16))
    }

    private var categoryFilterStrip: some View {
        ScrollViewReader { proxy in
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 8) {
                    ForEach(LibraryHomeFilter.allCases) { filter in
                        let selected = activeFilter == filter
                        Button {
                            activeFilter = filter
                        } label: {
                            Text(localized(filter.title))
                                .font(.subheadline.weight(.medium))
                                .foregroundColor(selected ? HubTheme.onPrimary : HubTheme.secondary)
                                .padding(.horizontal, 14)
                                .frame(minWidth: 56, minHeight: 34)
                                .background(selected ? HubTheme.primary : HubTheme.surface)
                                .clipShape(Capsule())
                                .overlay(
                                    Capsule().stroke(
                                        selected ? Color.clear : HubTheme.secondary.opacity(0.22),
                                        lineWidth: 1
                                    )
                                )
                        }
                        .buttonStyle(.plain)
                        .id(filter)
                    }
                }
                .padding(.vertical, 2)
            }
            .onAppear {
                if activeFilter != .all {
                    proxy.scrollTo(activeFilter, anchor: .center)
                }
            }
            .onChange(of: activeFilter) { target in
                withAnimation(.easeInOut(duration: 0.2)) {
                    proxy.scrollTo(target, anchor: .center)
                }
            }
        }
    }

    private func emptyStateView(hasSearch: Bool) -> some View {
        let icon: String
        let titleKey: String
        if hasSearch {
            icon = "magnifyingglass"
            titleKey = "没有找到相关游戏"
        } else {
            switch activeFilter {
            case .favorites:
                icon = "star"
                titleKey = "暂无收藏的游戏"
            case .installed:
                icon = "folder"
                titleKey = "暂无已安装的游戏"
            case .system4, .system35, .system13:
                icon = "puzzlepiece.extension"
                titleKey = "该引擎分类下暂无游戏"
            case .all:
                icon = "magnifyingglass"
                titleKey = "没有找到相关游戏"
            }
        }
        return VStack(spacing: 12) {
            Image(systemName: icon).font(.largeTitle).foregroundColor(HubTheme.secondary)
            Text(localized(titleKey)).font(.headline)
            if hasSearch {
                Button("清除搜索") { query = "" }
            } else if activeFilter != .all {
                Button("查看全部") { activeFilter = .all }
            }
        }.frame(maxWidth: .infinity).padding(32).modifier(HubCard())
    }

    private var sortMenu: some View {
        Menu {
            Picker("排序", selection: $sortMode) {
                ForEach(LibrarySortMode.allCases, id: \.self) { mode in
                    Text(localized(mode.title)).tag(mode)
                }
            }
        } label: {
            Label(localized(sortMode.shortTitle), systemImage: "arrow.up.arrow.down")
                .font(.subheadline.bold()).foregroundColor(HubTheme.primary)
                .padding(.horizontal, 12).frame(minHeight: 44)
                .background(HubTheme.surface).clipShape(Capsule())
        }
        .accessibilityLabel("排序")
        .accessibilityValue(localized(sortMode.shortTitle))
    }

    private var navigationHost: some View {
        NavigationLink(
            isActive: Binding(
                get: { openedEntry != nil },
                set: { active in if !active { openedEntry = nil } }
            )
        ) {
            if let entry = openedEntry {
                LibraryGameDestination(entry: entry, library: library, download: onlineDownload)
            }
        } label: {
            EmptyView()
        }
        .hidden()
    }

    private func migrateReclassifiedFavorites() {
        let installedEntries = LibraryEntry.build(
            games: library.games,
            sort: .catalog,
            includeOnline: false,
            locale: localized.language.locale,
            language: localized.language
        )
        let migrated = HubFavorites.migrated(favoriteIDsRaw, entries: installedEntries)
        if migrated != favoriteIDsRaw {
            favoriteIDsRaw = migrated
        }
    }

    private func gameGrid(_ items: [LibraryEntry]) -> some View {
        LazyVGrid(columns: [GridItem(.adaptive(minimum: 300), spacing: 14)], spacing: 14) {
            ForEach(items) { entry in
                Button {
                    openedEntry = entry
                } label: { gameCard(entry) }
                .buttonStyle(.plain)
            }
        }
    }

    private func gameCard(_ entry: LibraryEntry) -> some View {
        HStack(spacing: 16) {
            GameArtwork(game: entry.primary, catalogID: entry.catalog?.artwork)
            VStack(alignment: .leading, spacing: 10) {
                Text(entry.displayTitle(in: localized.language))
                    .font(.headline).foregroundColor(HubTheme.text).lineLimit(2)
                HStack(spacing: 6) {
                    LauncherGameStatusBadge(
                        catalogID: entry.catalog?.id,
                        installed: entry.primary != nil,
                        download: onlineDownload
                    )
                    if onlineInstall {
                        let hasChinese = entry.hasChinese
                        HubBadge(title: OnlineGame.chineseBadgeKey(hasChinese: hasChinese), tone: hasChinese ? .primary : .warning)
                    }
                }
            }
            Spacer(minLength: 0)
            Image(systemName: "chevron.right").font(.caption.bold()).foregroundColor(HubTheme.secondary)
        }.padding(16).frame(maxWidth: .infinity, alignment: .leading)
            .background(HubTheme.surface).clipShape(RoundedRectangle(cornerRadius: 22, style: .continuous))
            .accessibilityElement(children: .combine)
    }

    private var progressOverlay: some View {
        ZStack {
            Color.black.opacity(0.25).ignoresSafeArea()
            VStack(spacing: 20) {
                ProgressView().scaleEffect(1.2)
                Text(localized(library.importing ? "正在导入游戏" : "正在启动游戏")).font(.headline)
                if library.importing {
                    Text(library.importProgress).font(.caption).foregroundColor(HubTheme.secondary)
                        .multilineTextAlignment(.center).lineLimit(4)
                }
            }.padding(28).frame(maxWidth: 320).background(HubTheme.surface)
                .clipShape(RoundedRectangle(cornerRadius: 24)).padding()
        }.accessibilityAddTraits(.isModal)
    }
}

private final class OnlineDownloadHost: ObservableObject {
    let model = OnlineGameDownloadModel()
}

private final class LauncherListCache: ObservableObject {
    struct BaseKey: Equatable {
        let games: [Game]
        let sortMode: LibrarySortMode
        let includeOnline: Bool
        let language: HubLanguage
    }

    struct DisplayKey: Equatable {
        let base: BaseKey
        let filter: LibraryHomeFilter
        let favoriteIDsRaw: String
        let trimmedQuery: String
    }

    struct Snapshot {
        let entries: [LibraryEntry]
        let favorites: [LibraryEntry]
        let others: [LibraryEntry]
        let showFavorites: Bool
        let hasSearch: Bool
    }

    private var lastBaseKey: BaseKey?
    private var cachedBuilt: [LibraryEntry] = []
    private var lastDisplayKey: DisplayKey?
    private var cachedSnapshot: Snapshot?

    func snapshot(
        games: [Game],
        sortMode: LibrarySortMode,
        includeOnline: Bool,
        language: HubLanguage,
        filter: LibraryHomeFilter,
        favoriteIDsRaw: String,
        query: String
    ) -> Snapshot {
        let trimmed = query.trimmingCharacters(in: .whitespacesAndNewlines)
        let baseKey = BaseKey(
            games: games,
            sortMode: sortMode,
            includeOnline: includeOnline,
            language: language
        )
        let displayKey = DisplayKey(
            base: baseKey,
            filter: filter,
            favoriteIDsRaw: favoriteIDsRaw,
            trimmedQuery: trimmed
        )
        if let cachedSnapshot, lastDisplayKey == displayKey {
            return cachedSnapshot
        }
        let built: [LibraryEntry]
        if lastBaseKey == baseKey {
            built = cachedBuilt
        } else {
            built = LibraryEntry.build(
                games: games,
                sort: sortMode,
                includeOnline: includeOnline,
                locale: language.locale,
                language: language
            )
            lastBaseKey = baseKey
            cachedBuilt = built
        }
        let filtered = LibraryEntry.filter(built, by: filter, favoriteRawIDs: favoriteIDsRaw)
        let entries = trimmed.isEmpty ? filtered : filtered.filter {
            $0.matches(trimmed, language: language, includeChineseBadge: includeOnline)
        }
        let partitioned = HubFavorites.partition(entries, rawIDs: favoriteIDsRaw)
        let result = Snapshot(
            entries: entries,
            favorites: partitioned.favorites,
            others: partitioned.others,
            showFavorites: filter != .favorites && !partitioned.favorites.isEmpty,
            hasSearch: !trimmed.isEmpty
        )
        lastDisplayKey = displayKey
        cachedSnapshot = result
        return result
    }
}

private struct LauncherImportButton: View {
    @ObservedObject var download: OnlineGameDownloadModel
    let action: () -> Void

    var body: some View {
        Button(action: action) { Label("导入游戏", systemImage: "plus") }
            .buttonStyle(HubPrimaryButton()).disabled(download.running)
            .padding(.horizontal, 20).padding(.vertical, 12)
            .frame(maxWidth: 620).frame(maxWidth: .infinity)
            .background(HubTheme.background.opacity(0.96))
    }
}

private struct LauncherGameStatusBadge: View {
    let catalogID: String?
    let installed: Bool
    @ObservedObject var download: OnlineGameDownloadModel

    var body: some View {
        let installing = catalogID != nil && download.running && download.activeID == catalogID
        HubBadge(
            title: installing ? "下载中" : (installed ? "已安装" : "未安装"),
            tone: installing ? .info : (installed ? .success : .neutral)
        )
    }
}

private struct LibraryGameDestination: View {
    let entry: LibraryEntry
    @ObservedObject var library: GameLibrary
    let download: OnlineGameDownloadModel
    @Environment(\.dismiss) private var dismiss
    @State private var selectedID: String?

    var body: some View {
        let installations = entry.matchingInstallations(in: library.games)
        let resolvedSelection = entry.catalog.map { library.selectedInstallation(for: $0.id) } ?? selectedID
        let selectionBinding = Binding<String?>(
            get: { resolvedSelection },
            set: { newValue in
                if let catalog = entry.catalog {
                    library.setSelectedInstallation(newValue, for: catalog.id)
                } else {
                    selectedID = newValue
                }
            }
        )
        if let active = LibraryEntry.installation(in: installations, selectedID: resolvedSelection) {
            GameDetailView(game: active, library: library, download: download, catalog: entry.catalog,
                           installations: installations, selectedID: selectionBinding)
                .id(active.id)
        } else if let catalog = entry.catalog {
            OnlineGameDetailView(game: catalog, library: library, download: download)
        } else {
            Color.clear.onAppear { dismiss() }
        }
    }
}

struct FolderPicker: UIViewControllerRepresentable {
    var contentTypes: [UTType] = [.folder]
    let selected: (URL) -> Void
    func makeCoordinator() -> Coordinator { Coordinator(selected: selected) }
    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker = UIDocumentPickerViewController(forOpeningContentTypes: contentTypes, asCopy: false)
        picker.delegate = context.coordinator
        picker.allowsMultipleSelection = false
        return picker
    }
    func updateUIViewController(_ controller: UIDocumentPickerViewController, context: Context) {}
    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        let selected: (URL) -> Void
        init(selected: @escaping (URL) -> Void) { self.selected = selected }
        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
            if let url = urls.first { selected(url) }
        }
    }
}

private enum ArchivePicker {
    static let contentTypes: [UTType] = [.zip, .archive, .gzip] +
        ["7z", "rar", "tar", "tgz", "txz", "xz", "iso", "mdf", "fdi", "hdm", "hdi"].map {
            UTType(filenameExtension: $0) ?? .data
        }
}
