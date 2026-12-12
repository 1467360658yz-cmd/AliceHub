"""Small, checked macOS presentation adapters; fail when upstream structure changes."""
from checked_replace import replace_required as required

def adapt_review(name, s, block):
    if name == 'GameDetailView':
        s=required(s, 'bootMatchedState == nil || library.macRunningGamePaths.contains(MacPaths.identity(active.url))', 'bootMatchedState == nil || !library.macRunningGamePaths.isEmpty', count=4)
        s=required(s, 'guard let resolved = bootMatchedState else { return }', 'guard library.macRunningGamePaths.isEmpty, let resolved = bootMatchedState else { return }', count=2)
    if name == 'ModManagerModel':
        s=required(s, 'final class ModManagerModel:', '@MainActor final class ModManagerModel:')
    if name == 'ModInstaller':
        s=required(s, '@Published private(set)', '@MainActor @Published private(set)', count=7)
        s=required(s, 'private func start(', '@MainActor private func start(')
        for method in ['installOnlinePlan', 'installLocalArchive', 'installLocalDirectory', 'restoreVanilla']:
            s=required(s, '    func '+method+'(', '    @MainActor func '+method+'(')
        s=required(s, 'let publishStart = {', 'let publishStart: @MainActor () -> Void = {')
        s=required(s, 'if Thread.isMainThread { publishStart() } else { DispatchQueue.main.async(execute: publishStart) }', 'publishStart()')
    if name == 'SaveSync':
        # Refuse ambiguous case-only filenames before any writes on insensitive local volumes.
        s=required(s, 'let theirs = try scan(remote)', '''let theirs = try scan(remote)
        var identities: [String: String] = [:]
        for path in mine.union(theirs) {
            let identity = MacPaths.identity(local.appendingPathComponent(path))
            if let existing = identities[identity], existing != path { throw Failure.unsafePath }
            identities[identity] = path
        }''')
    if name == 'HubTheme':
        marker='(color.usingColorSpace(.deviceRGB) ?? color).getRed('
        # Each conversion has an explicit fallback suitable for its return type.
        for signature, fallback in [('static func formatHex', 'defaultCustomHex'), ('private static func relativeLuminance', '0')]:
            start=s.index(signature); end=s.index('\n    }', start)
            body=s[start:end]
            body=required(body, marker, 'guard let rgbColor = color.usingColorSpace(.sRGB) else { return '+fallback+' }\n        rgbColor.getRed(')
            s=s[:start]+body+s[end:]
        s=required(s, '(seed.usingColorSpace(.deviceRGB) ?? seed).getHue(', 'let rgbSeed = seed.usingColorSpace(.sRGB) ?? rgb(0x4455AA)\n        rgbSeed.getHue(')
        s=required(s, 'base.getHue(', 'guard let rgbBase = base.usingColorSpace(.sRGB) else { return rgb(0x4455AA) }\n        rgbBase.getHue(')
        s=required(s, '(from.usingColorSpace(.deviceRGB) ?? from).getRed(', 'guard let rgbFrom = from.usingColorSpace(.sRGB), let rgbTo = to.usingColorSpace(.sRGB) else { return rgb(0x4455AA) }\n        rgbFrom.getRed(')
        s=required(s, '(to.usingColorSpace(.deviceRGB) ?? to).getRed(', 'rgbTo.getRed(')
    if name == 'HubSettingsView':
        s=required(s, 'struct HubSettingsView: View {', 'struct HubSettingsView: View {\n    @EnvironmentObject private var sessions: MacGameSessions')
        s=required(s, '.disabled(syncing)', '.disabled(syncing || !sessions.entries.isEmpty)', count=6)
        s=required(s, 'WebDavSettingsView(gamesDir: games, parentSyncing: $syncing, canSync: true)', 'WebDavSettingsView(gamesDir: games, parentSyncing: $syncing, canSync: sessions.entries.isEmpty)')
        s=required(s, '{ GameLibrary.resolvedSaveDirectoryName(for: $0, documents: docs) }', '{ MacPaths.saveSyncName(game: Game(url: $0), name: GameLibrary.resolvedSaveDirectoryName(for: $0, documents: docs), bootEntry: GameLibrary.storedBootEntry(for: $0)) }')
        for signature in ['private func syncNow(picking folder: URL? = nil) {', 'private func exportAllSaves() {', 'private func importAllSaves(from url: URL) {']:
            s=required(s, signature, signature+'\n        guard sessions.entries.isEmpty else { return }')
        a=s.index('                    Toggle("检查更新"'); b=s.index('                    Toggle("在线安装"', a)
        s=s[:a]+s[b:]
    if name == 'LauncherView':
        a=s.index('        .task {\n            guard !didCheckForUpdates'); b=s.index('        .onChange(of: defaultHomeFilterRaw)',a)
        s=s[:a]+s[b:]
    if name == 'HubToolsView':
        s=required(s, 'HubCacheFiles(caches: MacPaths.caches, games: games)', 'HubCacheFiles(caches: MacPaths.caches, games: games, allowedRoot: MacPaths.root)')
        s=required(s, '["crash.log", "engine.log"].compactMap { name in\n                        HubToolFiles.logTail(directory.appendingPathComponent(name)).map { Log(id: name, text: $0) }\n                    }', '''let files = FileManager.default.enumerator(at: directory, includingPropertiesForKeys: [.isRegularFileKey, .isSymbolicLinkKey], options: [.skipsHiddenFiles])
                    return (files?.allObjects as? [URL] ?? []).compactMap { url -> (String, URL)? in
                        guard ["log", "txt"].contains(url.pathExtension.lowercased()),
                              let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey]),
                              values.isRegularFile == true, values.isSymbolicLink != true,
                              let rel = HubToolFiles.relativePath(of: url, in: directory) else { return nil }
                        return (rel, url)
                    }.sorted { $0.0 < $1.0 }.compactMap { rel, url in
                        HubToolFiles.logTail(url).map { Log(id: rel, text: $0) }
                    }''')
        s=required(s, '}.modifier(HubAppearanceModifier())', '}.modifier(MacSheetSize()).modifier(HubAppearanceModifier())')
    if name == 'GameDisplayScaleView':
        s=required(s, '''        .onAppear {
            saved = Dictionary(uniqueKeysWithValues: GameDisplayScale.allCases.map { ($0, $0.percent(for: gameID)) })
        }''', '''        .onAppear {
            saved = Dictionary(uniqueKeysWithValues: GameDisplayScale.allCases.map { ($0, $0.percent(for: gameID)) })
        }
        .onReceive(NotificationCenter.default.publisher(for: UserDefaults.didChangeNotification)) { _ in
            saved = Dictionary(uniqueKeysWithValues: GameDisplayScale.allCases.map { ($0, $0.percent(for: gameID)) })
        }''')
    if name == 'TouchControlsGuideView':
        a=s.index('                    TabView(selection: $currentPage)'); b=s.index('                    pagerControls',a)
        s=s[:a]+'''                    heroPage(items[safeIndex], isActive: true, stageHeight: stageHeight, compact: isCompactHeight)
                        .padding(.horizontal, 16)
                        .frame(height: pagerHeight)
                        .id(selectedEngine)

'''+s[b:]
    for key in ['macOS 使用滑鼠、鍵盤與實體手柄；手柄設定在下次啟動 System 4 遊戲時套用。其他引擎可使用遊戲內控制選單。', '選擇 Finder 中的同步資料夾。啟動前雙向同步，遊戲結束後上傳；發生衝突時保留兩份，覆蓋前會備份。亦可使用 ZIP 匯入與匯出。', '拷貝報告']:
        s=s.replace('"'+key+'"', 'macLocalized("'+key+'")')
    return s
