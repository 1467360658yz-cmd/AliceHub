#!/usr/bin/env python3
"""Reuse upstream SwiftUI pages; adapt only platform-specific presentation code."""
from pathlib import Path
import re
import runpy
adapt_queue = runpy.run_path(str(Path(__file__).with_name("queue-pages.py")))["adapt_queue"]
root=Path(__file__).resolve().parents[2]; dst=root/'macos/Shared';dst.mkdir(exist_ok=True)
names='LauncherView GameDetailView HubSettingsView AiTranslateSettingsView HubTheme GameArtwork GameExecutableIcon LibraryEntries OnlineGameCatalog OnlineGameDetailView OnlineGameInstaller BackgroundActivity ModCatalog ModInstaller ModManagerModel ModManagerView ModOverlay ModReleaseDetail ModArchiveExtractor UncensoredPatch UncensoredPatchView SaveManager SaveManagerView SaveSync SaveZip AllCgSaveCatalog GlobalSaveEditor GlobalSaveEditorView SaveEditorView ModifierBridge ModifierView ModifierEditor ModifierGamePanels GamepadEditor GameDisplayScaleView HubToolsView TouchControlsGuideView UpdateCheck'.split()
def must_replace(s, old, new, count=-1, label=''):
 if old not in s:
  raise AssertionError(f'Expected pattern not found in {label}: {old!r}')
 return s.replace(old, new, count) if count >= 0 else s.replace(old, new)

def block(s,start,replacement):
 a=s.index(start); b=s.index('{',a); depth=1; i=b+1
 while depth:
  if s[i]=='{':depth+=1
  elif s[i]=='}':depth-=1
  i+=1
 return s[:a]+replacement+s[i:]
adapt_review = runpy.run_path(str(Path(__file__).with_name("review-pages.py")))["adapt_review"]
direct_shared = 'ModifierGamePanels BackgroundActivity GameExecutableIcon LibraryEntries OnlineGameInstaller ModArchiveExtractor ModOverlay SaveZip GlobalSaveEditor UpdateCheck'.split()
names = [name for name in names if name not in direct_shared]
outputs = {}
for name in names:
 s=(root/'ios/App'/f'{name}.swift').read_text()
 s=re.sub(r'\.navigationTitle\("([^"\n]*)"\)', lambda m: '.navigationTitle(hubText("' + m.group(1) + '"))', s)
 s=s.replace('import UIKit','import AppKit').replace('.navigationBarTitleDisplayMode(.inline)','').replace('.navigationBarBackButtonHidden(busy)','')
 s=s.replace('.navigationBarTrailing','.primaryAction').replace('.navigationBarLeading','.navigation')
 s=s.replace('.navigationViewStyle(.stack)','').replace('.listStyle(.insetGrouped)','.listStyle(.inset)')
 s=s.replace('.textInputAutocapitalization(.never)','').replace('.textInputAutocapitalization(.characters)','').replace('.keyboardType(.numbersAndPunctuation)','')
 s=s.replace('FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]', 'MacPaths.root')
 s=s.replace('files.urls(for: .documentDirectory, in: .userDomainMask)[0]', 'MacPaths.root')
 s=s.replace('FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0]', 'MacPaths.caches')
 s=s.replace('files.urls(for: .cachesDirectory, in: .userDomainMask)[0]', 'MacPaths.caches')
 s=s.replace('NavigationView {','NavigationStack {').replace('.tabViewStyle(.page(indexDisplayMode: .never))', '.tabViewStyle(.automatic)').replace('.tabViewStyle(.page(indexDisplayMode: .always))', '.tabViewStyle(.automatic)')
 if name in ['UncensoredPatchView', 'ModManagerView', 'SaveManagerView', 'GamepadEditor', 'SaveEditorView', 'HubSettingsView']:
  s=must_replace(s, '.modifier(HubAppearanceModifier())', '.modifier(MacSheetSize()).modifier(HubAppearanceModifier())', 1, name)
 if name=='ModifierBridge':
  s=runpy.run_path(str(Path(__file__).with_name('modifier-pages.py')))['adapt_modifier'](s, block)
  s=must_replace(s, 'guard let raw = modifier_api_read_local_save_summary(url.path) else { return [:] }\n        defer { free(raw) }\n        return parse(String(cString: raw))','return parse(MacEngineTool.text(["read-local", url.path]) ?? "{}")', label=name)
  s=must_replace(s, 'guard let raw = modifier_api_read_global_save_summary(global, collection) else { return [:] }\n        defer { free(raw) }\n        return parse(String(cString: raw))','return parse(MacEngineTool.text(["read-global", global, collection]) ?? "{}")', label=name)
  s=must_replace(s, 'modifier_api_write_global_save_mod(global, collection, json)','MacEngineTool.succeeded(["write-global", global, collection, json])', label=name)
  s=must_replace(s, 'modifier_api_write_local_save_mod(url.path, json)','MacEngineTool.succeeded(["write-local", url.path, json])', label=name)
 if name in ['ModifierView', 'ModifierEditor']:
  s=must_replace(s, 'Form {', 'List {', label=name)
 if name=='ModifierView':
  s=must_replace(s, '''            switch engine {
            case .system35:
                mask = xsystem35_modifier_get_locks()
            case .system3:
                if let game { mask = ModifierBridge.system3LockMask(gameID: game.id) }
            case .system4:
                if let lockGame = game?.lockGame {
                    mask = ModifierBridge.lockMask(lockGame)
                } else if let game {
                    mask = ModifierBridge.lockMask(gameID: game.id)
                }
            }''', '''            switch engine {
            case .system35:
                if let loaded = await MacModifierClient.readNumberAsync("getLocks") { mask = loaded }
            case .system3:
                if let game, let loaded = await MacModifierClient.readNumberAsync("getGameLocks", ["gameID": game.id]) { mask = loaded }
            case .system4:
                if let lockGame = game?.lockGame {
                    if let loaded = await MacModifierClient.readNumberAsync("getLocks", ["game": lockGame.rawValue]) { mask = loaded }
                } else if let game {
                    if let loaded = await MacModifierClient.readNumberAsync("getGameLocks", ["gameID": game.id]) { mask = loaded }
                }
            }''', label=name)
  s=must_replace(s, '''                    ModifierBridge.setStreamerMode(!enabled)
                    mask = ModifierBridge.lockMask(MODIFIER_LOCK_RANCE10)
                    live.removeValue(forKey: "streamerMode")
                    refreshID += 1''', '''                    let nextEnabled = !enabled
                    live.removeValue(forKey: "streamerMode")
                    Task {
                        if let updated = await ModifierBridge.setStreamerModeAsync(nextEnabled) {
                            mask = updated
                        }
                        refreshID += 1
                    }''', label=name)
  for old, new in [('xsystem35_modifier_set_locks(value)', 'MacModifierClient.sendAsync("setLocks", ["mask": value])'), ('xsystem35_modifier_apply_action(item.action)', 'MacModifierClient.sendAsync("action35", ["action": item.action])')]:
   s=must_replace(s, old, new, label=name)
 if name=='LauncherView':
  s=must_replace(s, '@StateObject private var library = GameLibrary()', '@ObservedObject var library: GameLibrary', label=name)
  s=must_replace(s, 'init(pendingOpenURL: Binding<URL?> = .constant(nil)) {','init(library: GameLibrary, pendingOpenURL: Binding<URL?> = .constant(nil)) {\n        self.library = library', label=name)
  s=block(s,'struct FolderPicker:', '''struct FolderPicker: View {
    var contentTypes: [UTType] = [.folder]
    let selected: (URL) -> Void
    var body: some View { MacFilePanel(folder: contentTypes.contains(.folder), contentTypes: contentTypes) { urls in if let url = urls.first { selected(url) } } }
}''')
 if name=='HubTheme':
  s=must_replace(s, 'struct HubAppearanceModifier: ViewModifier {', 'struct HubAppearanceModifier: ViewModifier {\n    @AppStorage(HubLanguage.storageKey) private var selectedLanguage = HubLanguage.system.rawValue', label=name)
  s=must_replace(s, '.environment(\\.hubThemeRevision, revision)', '.environment(\\.locale, (HubLanguage(rawValue: selectedLanguage) ?? .system).locale)\n            .environment(\\.hubThemeRevision, revision)', label=name)
  s=s.replace('UIColor','NSColor')
  for color in ['color','from','to','seed']:
   s=s.replace(color+'.getRed(', '('+color+'.usingColorSpace(.deviceRGB) ?? '+color+').getRed(').replace(color+'.getHue(', '('+color+'.usingColorSpace(.deviceRGB) ?? '+color+').getHue(')
  s=s.replace('guard (color.usingColorSpace(.deviceRGB) ?? color).getRed(&r, green: &g, blue: &b, alpha: &a) else { return defaultCustomHex }','(color.usingColorSpace(.deviceRGB) ?? color).getRed(&r, green: &g, blue: &b, alpha: &a)')
  s=s.replace('Color(NSColor { traits in','Color(nsColor: NSColor(name: nil) { appearance in').replace('traits.userInterfaceStyle == .dark','appearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua')
  s=block(s,'    var interfaceStyle:', '')
  s=block(s,'@MainActor\nenum HubAppearanceTransition', '''@MainActor enum HubAppearanceTransition {
    static func syncWindows(to appearance: HubAppearance) { NSApp.appearance = appearance == .system ? nil : NSAppearance(named: appearance == .dark ? .darkAqua : .aqua) }
    static func transition(to appearance: HubAppearance, commit: () -> Void) { commit(); syncWindows(to: appearance) }
    static func transitionPalette(commit: () -> Void) { commit() }
}''')
 if name in ['SaveManager', 'SaveSync']:
  s=s.replace('FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]', 'MacPaths.root.appendingPathComponent("Support")').replace('files.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]', 'MacPaths.root.appendingPathComponent("Support")')
 if name=='SaveSync':
  s=must_replace(s, '    private let game: String', '    private let localParts: [String]\n    private let game: String', label=name)
  s=must_replace(s, '    init(game: String, documents: URL, folder: URL,\n         state: URL? = nil, beforeLocalChange: @escaping () throws -> Void = {}) {', '    init(game: String, documents: URL, folder: URL,\n         state: URL? = nil, localDirectory: URL? = nil, beforeLocalChange: @escaping () throws -> Void = {}) {', label=name)
  s=must_replace(s, '        local = documents.appendingPathComponent("Saves").appendingPathComponent(game)', '        let parts = MacPaths.saveComponents(for: localDirectory, name: game, root: documents)\n        localParts = parts\n        local = localDirectory ?? documents.appendingPathComponent(parts.joined(separator: "/"))', label=name)
  s=must_replace(s, '["Saves", game]', 'localParts', label=name)
  s=must_replace(s, '''    private static func state(game: String, support: URL?) -> URL {
        let id = UserDefaults.standard.string(forKey: folderIDKey) ?? "default"
        return (support ?? MacPaths.root.appendingPathComponent("Support"))
            .appendingPathComponent("save_sync/\\(id)/\\(game).json")
    }''', '''    private static func state(game: String, support: URL?, documents: URL? = nil, localDirectory: URL? = nil) -> URL {
        let id = UserDefaults.standard.string(forKey: folderIDKey) ?? "default"
        let root = documents ?? MacPaths.root
        let parts = MacPaths.saveComponents(for: localDirectory, name: game, root: root)
        let key = MacPaths.scopedKey(game: game, components: parts)
        return (support ?? MacPaths.root.appendingPathComponent("Support"))
            .appendingPathComponent("save_sync/\\(id)/\\(key).json")
    }''', label=name)
  s=must_replace(s, '    private static func make(game: String, folder: URL, documents: URL?, support: URL?) -> SaveSync {\n        let root = documents ?? MacPaths.root\n        let manager = SaveManager(game: game, documents: root, support: support) { _, _ in }\n        return SaveSync(game: game, documents: root, folder: folder, state: state(game: game, support: support)) { try manager.backup() }\n    }', '    private static func make(game: String, folder: URL, documents: URL?, support: URL?, localDirectory: URL? = nil) -> SaveSync {\n        let root = documents ?? MacPaths.root\n        let manager = SaveManager(game: game, directoryURL: localDirectory, documents: root, support: support) { _, _ in }\n        return SaveSync(game: game, documents: root, folder: folder, state: state(game: game, support: support, documents: root, localDirectory: localDirectory), localDirectory: localDirectory) { try manager.backup() }\n    }', label=name)
  s=must_replace(s, '    @discardableResult static func sync(game: String, mode: SaveSync.Mode = .twoWay,\n                                       documents: URL? = nil, support: URL? = nil,\n                                       isCancelled: () -> Bool = { false }) throws -> SaveSync.Summary? {\n        guard !isCancelled() else { return nil }\n        return try withFolder { folder in\n            try make(game: game, folder: folder, documents: documents, support: support).sync(mode: mode, isCancelled: isCancelled)\n        }\n    }', '    @discardableResult static func sync(game: String, mode: SaveSync.Mode = .twoWay,\n                                       documents: URL? = nil, support: URL? = nil,\n                                       localDirectory: URL? = nil,\n                                       isCancelled: () -> Bool = { false }) throws -> SaveSync.Summary? {\n        guard !isCancelled() else { return nil }\n        return try withFolder { folder in\n            try make(game: game, folder: folder, documents: documents, support: support, localDirectory: localDirectory).sync(mode: mode, isCancelled: isCancelled)\n        }\n    }', label=name)
  s=must_replace(s, 'make(game: manager.game, folder: folder, documents: documents, support: support)', 'make(game: manager.game, folder: folder, documents: documents, support: support, localDirectory: manager.directory)', label=name)
  s=must_replace(s, '''    static func conflictedPaths(game: String, support: URL? = nil) -> [String] {
        guard isConfigured else { return [] }
        let stateURL = state(game: game, support: support)
        let dummy = URL(fileURLWithPath: "/")
        return SaveSync(game: game, documents: dummy, folder: dummy, state: stateURL).conflictedPaths()
    }

    static func clearConflictsAfterLocalReplace(game: String, paths: Set<String>? = nil,
                                                documents: URL? = nil, support: URL? = nil) {
        _ = try? withFolder { folder in
            make(game: game, folder: folder, documents: documents, support: support)
                .clearConflictsAfterLocalReplace(paths: paths)
        }
    }

    static func resolveConflict(game: String, path: String, keepLocal: Bool,
                                documents: URL? = nil, support: URL? = nil) throws {
        let resolved: Void? = try withFolder { folder in
            try make(game: game, folder: folder, documents: documents, support: support)
                .resolveConflict(path: path, keepLocal: keepLocal)
        }
        if resolved == nil { throw SaveSync.Failure.folderUnavailable }
    }''', '''    static func conflictedPaths(game: String, documents: URL? = nil, support: URL? = nil, localDirectory: URL? = nil) -> [String] {
        guard isConfigured else { return [] }
        let stateURL = state(game: game, support: support, documents: documents, localDirectory: localDirectory)
        let dummy = URL(fileURLWithPath: "/")
        return SaveSync(game: game, documents: dummy, folder: dummy, state: stateURL, localDirectory: localDirectory).conflictedPaths()
    }

    static func clearConflictsAfterLocalReplace(game: String, paths: Set<String>? = nil,
                                                documents: URL? = nil, support: URL? = nil,
                                                localDirectory: URL? = nil) {
        _ = try? withFolder { folder in
            make(game: game, folder: folder, documents: documents, support: support, localDirectory: localDirectory)
                .clearConflictsAfterLocalReplace(paths: paths)
        }
    }

    static func resolveConflict(game: String, path: String, keepLocal: Bool,
                                documents: URL? = nil, support: URL? = nil,
                                localDirectory: URL? = nil) throws {
        let resolved: Void? = try withFolder { folder in
            try make(game: game, folder: folder, documents: documents, support: support, localDirectory: localDirectory)
                .resolveConflict(path: path, keepLocal: keepLocal)
        }
        if resolved == nil { throw SaveSync.Failure.folderUnavailable }
    }''', label=name)
  s=must_replace(s, '''    static func syncAll(documents: URL? = nil, support: URL? = nil) throws -> SaveSync.Summary? {
        let files = FileManager.default
        let saves = (documents ?? MacPaths.root).appendingPathComponent("Saves")
        return try withFolder { folder in
            func names(_ url: URL) -> [String] {
                ((try? files.contentsOfDirectory(at: url, includingPropertiesForKeys: [.isDirectoryKey])) ?? [])
                    .filter { !$0.lastPathComponent.hasPrefix(".") && (try? $0.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true }
                    .map(\\.lastPathComponent)
            }
            var total = SaveSync.Summary()
            for game in names(saves).sorted() {
                let result = try make(game: game, folder: folder, documents: documents, support: support).sync(mode: .uploadOnly)
                total.pushed += result.pushed
                total.conflicts += result.conflicts
                total.skipped += result.skipped
            }
            return total
        }
    }''', '''    static func syncAll(documents: URL? = nil, support: URL? = nil) throws -> SaveSync.Summary? {
        let root = documents ?? MacPaths.root
        return try withFolder { folder in
            var total = SaveSync.Summary()
            for location in MacPaths.allSaveLocations(root: root) {
                let result = try make(game: location.syncName, folder: folder, documents: root, support: support, localDirectory: location.directory).sync(mode: .uploadOnly)
                total.pushed += result.pushed
                total.conflicts += result.conflicts
                total.skipped += result.skipped
            }
            return total
        }
    }''', label=name)
  s=must_replace(s, '''    private struct AllSavesArchiveManifest: Codable {
        let version: Int
        let kind: String
    }''', '''    private struct AllSavesArchiveLocation: Codable {
        let syncName: String
        let components: [String]
    }

    private struct AllSavesArchiveManifest: Codable {
        let version: Int
        let kind: String
        let locations: [String: AllSavesArchiveLocation]?
    }''', label=name)
  s=must_replace(s, '''        let saves = root.appendingPathComponent("Saves")
        guard files.fileExists(atPath: saves.path) else { throw SaveSync.Failure.noSavesToExport }

        let manifestData = try JSONEncoder().encode(AllSavesArchiveManifest(version: 1, kind: "all-saves"))
        let keys: [URLResourceKey] = [.isDirectoryKey, .isSymbolicLinkKey, .contentModificationDateKey, .fileSizeKey]
        var entries: [SaveZip.StreamEntry] = []
        var games: Set<String> = []
        var totalBytes = manifestData.count''', '''        let locations = MacPaths.allBackupSaveLocations(root: root)
        guard !locations.isEmpty else { throw SaveSync.Failure.noSavesToExport }

        let keys: [URLResourceKey] = [.isDirectoryKey, .isSymbolicLinkKey, .contentModificationDateKey, .fileSizeKey]
        var entries: [SaveZip.StreamEntry] = []
        var games: Set<String> = []
        var locationMetadata: [String: AllSavesArchiveLocation] = [:]
        var totalBytes = 0''', label=name)
  s=must_replace(s, '''        try visit(saves, [])
        guard !entries.isEmpty else { throw SaveSync.Failure.noSavesToExport }

        var archiveEntries = [SaveZip.StreamEntry(name: allSavesManifestEntryName, source: .data(manifestData), modified: Date())]''', '''        for location in locations {
            try visit(location.directory, [location.archiveKey])
            if games.contains(location.archiveKey) {
                locationMetadata[location.archiveKey] = AllSavesArchiveLocation(
                    syncName: location.syncName,
                    components: location.relativeComponents
                )
            }
        }
        guard !entries.isEmpty else { throw SaveSync.Failure.noSavesToExport }

        let needsLocationManifest = locationMetadata.contains { key, meta in
            meta.components != ["Saves", key] || meta.syncName != key
        }
        let manifestData = try JSONEncoder().encode(
            AllSavesArchiveManifest(
                version: needsLocationManifest ? 2 : 1,
                kind: "all-saves",
                locations: needsLocationManifest ? locationMetadata : nil
            )
        )
        guard manifestData.count <= SaveZip.maxEntryDecompressedBytes,
              manifestData.count <= SaveZip.maxTotalDecompressedBytes - totalBytes else {
            throw SaveSync.Failure.archiveTooLarge
        }
        var archiveEntries = [SaveZip.StreamEntry(name: allSavesManifestEntryName, source: .data(manifestData), modified: Date())]''', label=name)
  s=must_replace(s, '''        let root = documents ?? MacPaths.root
        let saves = root.appendingPathComponent("Saves")''', '''        let root = documents ?? MacPaths.root''', label=name)
  s=must_replace(s, '''        var hasValidManifest = false
        var grouped: [String: [(parts: [String], entry: SaveZip.Entry)]] = [:]
        for entry in entries {
            guard !entry.name.hasSuffix("/") else { continue }
            if entry.name == allSavesManifestEntryName {
                if let manifest = try? JSONDecoder().decode(AllSavesArchiveManifest.self, from: entry.data),
                   manifest.version == 1, manifest.kind == "all-saves" {
                    hasValidManifest = true
                }
                continue
            }''', '''        var manifestVersion: Int?
        var manifestLocations: [String: AllSavesArchiveLocation] = [:]
        var grouped: [String: [(parts: [String], entry: SaveZip.Entry)]] = [:]
        for entry in entries {
            guard !entry.name.hasSuffix("/") else { continue }
            if entry.name == allSavesManifestEntryName {
                if let manifest = try? JSONDecoder().decode(AllSavesArchiveManifest.self, from: entry.data),
                   (manifest.version == 1 || manifest.version == 2), manifest.kind == "all-saves" {
                    manifestVersion = manifest.version
                    manifestLocations = manifest.locations ?? [:]
                }
                continue
            }''', label=name)
  s=must_replace(s, '''        guard hasValidManifest else { throw SaveSync.Failure.notAllSavesBackup }
        guard !grouped.isEmpty else { throw SaveSync.Failure.invalidBackupArchive }

        try files.createDirectory(at: saves, withIntermediateDirectories: true)
        var written = 0
        for game in grouped.keys.sorted() {
            let gameDir = saves.appendingPathComponent(game)
            if (try? files.destinationOfSymbolicLink(atPath: gameDir.path)) != nil {
                throw SaveSync.Failure.unsafePath
            }
            var isGameDir: ObjCBool = false
            if files.fileExists(atPath: gameDir.path, isDirectory: &isGameDir) {
                guard isGameDir.boolValue else { throw SaveSync.Failure.unsafePath }
                let manager = SaveManager(game: game, documents: root, support: support) { _, _ in }
                try manager.backup()
            }
            let baseCanonical = saves.resolvingSymlinksInPath().standardizedFileURL.pathComponents
            var restoredPaths = Set<String>()
            for item in grouped[game] ?? [] {
                var target = gameDir
                for part in item.parts {
                    target = target.appendingPathComponent(part)
                    if (try? files.destinationOfSymbolicLink(atPath: target.path)) != nil {
                        throw SaveSync.Failure.unsafePath
                    }
                }
                let parent = target.deletingLastPathComponent()
                try files.createDirectory(at: parent, withIntermediateDirectories: true)
                let parentCanonical = parent.resolvingSymlinksInPath().standardizedFileURL.pathComponents
                guard parentCanonical.starts(with: baseCanonical) else { throw SaveSync.Failure.unsafePath }
                try item.entry.data.write(to: target, options: .atomic)
                try? files.setAttributes([.modificationDate: item.entry.modified], ofItemAtPath: target.path)
                restoredPaths.insert(item.parts.joined(separator: "/"))
                written += 1
            }
            if !restoredPaths.isEmpty {
                SaveSyncFolder.clearConflictsAfterLocalReplace(game: game, paths: restoredPaths, documents: root, support: support)
            }
        }''', '''        guard let manifestVersion else { throw SaveSync.Failure.notAllSavesBackup }
        guard !grouped.isEmpty else { throw SaveSync.Failure.invalidBackupArchive }

        try files.createDirectory(at: root, withIntermediateDirectories: true)
        let rootCanonical = root.resolvingSymlinksInPath().standardizedFileURL.pathComponents
        let caseSensitiveVolume = (try? root.resourceValues(forKeys: [.volumeSupportsCaseSensitiveNamesKey]).volumeSupportsCaseSensitiveNames) ?? false

        struct PlannedRestore {
            let archiveKey: String
            let targetComponents: [String]
            let syncName: String
        }
        var plan: [PlannedRestore] = []
        var seenDestinations: Set<String> = []
        for archiveKey in grouped.keys.sorted() {
            let targetComponents: [String]
            let syncName: String
            if manifestVersion == 2 {
                guard let meta = manifestLocations[archiveKey],
                      let validated = MacPaths.validateBackupRelativeComponents(meta.components),
                      !meta.syncName.isEmpty, meta.syncName != ".", meta.syncName != "..",
                      !meta.syncName.hasPrefix("."), meta.syncName != "__MACOSX",
                      !meta.syncName.contains("/"), !meta.syncName.contains("\\\\"), !meta.syncName.contains("\\0") else {
                    throw SaveSync.Failure.unsafePath
                }
                targetComponents = validated
                syncName = meta.syncName
            } else {
                targetComponents = ["Saves", archiveKey]
                syncName = archiveKey
            }
            let rawDest = targetComponents.joined(separator: "/")
            let destKey = caseSensitiveVolume ? rawDest : rawDest.lowercased()
            guard seenDestinations.insert(destKey).inserted else {
                throw SaveSync.Failure.unsafePath
            }
            var seenFiles: Set<String> = []
            for item in grouped[archiveKey] ?? [] {
                let rawRel = item.parts.joined(separator: "/")
                let relKey = caseSensitiveVolume ? rawRel : rawRel.lowercased()
                guard seenFiles.insert(relKey).inserted else {
                    throw SaveSync.Failure.unsafePath
                }
            }
            plan.append(PlannedRestore(archiveKey: archiveKey, targetComponents: targetComponents, syncName: syncName))
        }

        var written = 0
        for entry in plan {
            var gameDir = root
            for component in entry.targetComponents {
                gameDir = gameDir.appendingPathComponent(component)
                if (try? files.destinationOfSymbolicLink(atPath: gameDir.path)) != nil {
                    throw SaveSync.Failure.unsafePath
                }
            }
            let gameParent = gameDir.deletingLastPathComponent()
            try files.createDirectory(at: gameParent, withIntermediateDirectories: true)
            let gameParentCanonical = gameParent.resolvingSymlinksInPath().standardizedFileURL.pathComponents
            guard gameParentCanonical.starts(with: rootCanonical) else { throw SaveSync.Failure.unsafePath }
            var isGameDir: ObjCBool = false
            if files.fileExists(atPath: gameDir.path, isDirectory: &isGameDir) {
                guard isGameDir.boolValue else { throw SaveSync.Failure.unsafePath }
                let manager = SaveManager(game: entry.syncName, directoryURL: gameDir, documents: root, support: support) { _, _ in }
                try manager.backup()
            } else {
                try files.createDirectory(at: gameDir, withIntermediateDirectories: true)
            }
            let baseCanonical = gameDir.resolvingSymlinksInPath().standardizedFileURL.pathComponents
            guard baseCanonical.starts(with: rootCanonical) else { throw SaveSync.Failure.unsafePath }
            var restoredPaths = Set<String>()
            for item in grouped[entry.archiveKey] ?? [] {
                var target = gameDir
                for part in item.parts {
                    target = target.appendingPathComponent(part)
                    if (try? files.destinationOfSymbolicLink(atPath: target.path)) != nil {
                        throw SaveSync.Failure.unsafePath
                    }
                }
                let parent = target.deletingLastPathComponent()
                try files.createDirectory(at: parent, withIntermediateDirectories: true)
                let parentCanonical = parent.resolvingSymlinksInPath().standardizedFileURL.pathComponents
                guard parentCanonical.starts(with: baseCanonical) else { throw SaveSync.Failure.unsafePath }
                try item.entry.data.write(to: target, options: .atomic)
                try? files.setAttributes([.modificationDate: item.entry.modified], ofItemAtPath: target.path)
                restoredPaths.insert(item.parts.joined(separator: "/"))
                written += 1
            }
            if !restoredPaths.isEmpty {
                SaveSyncFolder.clearConflictsAfterLocalReplace(game: entry.syncName, paths: restoredPaths, documents: root, support: support, localDirectory: gameDir)
            }
        }''', label=name)
  s=must_replace(s, '''        let savesRoot = root.appendingPathComponent("Saves")
        var keys: Set<String> = []
        if let children = try? FileManager.default.contentsOfDirectory(at: savesRoot, includingPropertiesForKeys: [.isDirectoryKey]) {
            for child in children {
                let name = child.lastPathComponent
                if !name.hasPrefix("."), isSafeSegment(name), (try? child.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true {
                    keys.insert(name)
                }
            }
        }
        if let gamesDir, let gameChildren = try? FileManager.default.contentsOfDirectory(at: gamesDir, includingPropertiesForKeys: [.isDirectoryKey]) {
            for child in gameChildren {
                let rawName = child.lastPathComponent
                guard !rawName.hasPrefix("."), (try? child.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { continue }
                let resolved = resolveGameKey(child)
                if !resolved.hasPrefix("."), isSafeSegment(resolved) {
                    keys.insert(resolved)
                }
            }
        }''', '''        var keys: Set<String> = []
        for location in MacPaths.allSaveLocations(root: root) {
            if isSafeSegment(location.syncName) && !location.syncName.hasPrefix(".") {
                keys.insert(location.syncName)
            }
        }
        var scanGameDirs: [URL] = []
        if let gamesDir { scanGameDirs.append(gamesDir) }
        for engine in ["system3", "xsystem35", "xsystem4"] {
            scanGameDirs.append(root.appendingPathComponent("\\(engine)/games"))
        }
        for dir in scanGameDirs {
            if let gameChildren = try? FileManager.default.contentsOfDirectory(at: dir, includingPropertiesForKeys: [.isDirectoryKey]) {
                for child in gameChildren {
                    let rawName = child.lastPathComponent
                    guard !rawName.hasPrefix("."), (try? child.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { continue }
                    let resolved = resolveGameKey(child)
                    if !resolved.hasPrefix("."), isSafeSegment(resolved) {
                        keys.insert(resolved)
                    }
                }
            }
        }''', label=name)
  s=must_replace(s, '''        let savesRoot = root.appendingPathComponent("Saves")

        var localDirs: [String: URL] = [:]
        if let children = try? FileManager.default.contentsOfDirectory(at: savesRoot, includingPropertiesForKeys: [.isDirectoryKey]) {
            for child in children {
                let name = child.lastPathComponent
                if !name.hasPrefix("."), (try? child.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true {
                    localDirs[name] = child
                }
            }
        }''', '''        let savesRoot = root.appendingPathComponent("Saves")

        var localDirs: [String: URL] = [:]
        for location in MacPaths.allSaveLocations(root: root) {
            if localDirs[location.syncName] == nil {
                localDirs[location.syncName] = location.directory
            }
        }''', label=name)
  s=must_replace(s, '''        let manager = SaveManager(game: game, documents: documents, support: support) { _, _ in }''', '''        let manager = SaveManager(game: game, directoryURL: localDir, documents: documents, support: support) { _, _ in }''', label=name)
 if name=='GamepadEditor':
  s=block(s, 'Section(header: Text(padText("Virtual Gamepad")))', 'Section { Text("macOS 使用滑鼠、鍵盤與實體手柄；System 4 與 System 3.5 遊戲儲存設定後會即時生效。") }')
  s=must_replace(s, '''                        if let game, !override { store.removeOverride(for: game) }
                        else { store.save(profile, for: game) }
                        close()''', '''                        if let game, !override { store.removeOverride(for: game) }
                        else { store.save(profile, for: game) }
                        if let handler = MacModifierClient.reloadGamepadHandler {
                            handler(game)
                        } else {
                            MacModifierClient.hotReloadGamepad(json: store.active(game).engineJSON())
                        }
                        close()''', label=name)
 if name=='HubSettingsView':
  s=re.sub(r'Text\("在“文件”.*?\)\n', 'Text("選擇 Finder 中的同步資料夾。啟動前雙向同步，遊戲結束後上傳；發生衝突時保留兩份，覆蓋前會備份。亦可使用 ZIP 匯入與匯出。")\n', s)
 if name=='SaveManager':
  s=must_replace(s, 'init(game: String, documents:', 'init(game: String, directoryURL: URL? = nil, documents:', label=name)
  s=must_replace(s, '''        directory = (documents ?? MacPaths.root).appendingPathComponent("Saves").appendingPathComponent(game)
        backupDirectory = (support ?? MacPaths.root.appendingPathComponent("Support")).appendingPathComponent("save_backups").appendingPathComponent(game)''', '''        let resolvedRoot = documents ?? MacPaths.root
        let resolvedParts = MacPaths.saveComponents(for: directoryURL, name: game, root: resolvedRoot)
        directory = directoryURL ?? resolvedRoot.appendingPathComponent(resolvedParts.joined(separator: "/"))
        let backupKey = MacPaths.scopedKey(game: game, components: resolvedParts)
        backupDirectory = (support ?? MacPaths.root.appendingPathComponent("Support")).appendingPathComponent("save_backups").appendingPathComponent(backupKey)''', label=name)
 if name=='GameArtwork':
  s=s.replace('raw.preparingForDisplay() ?? raw', 'raw').replace('decoded.cgImage.map', 'decoded.cgImage(forProposedRect: nil, context: nil, hints: nil).map').replace('UIImage(cgImage: cgImage)', 'NSImage(cgImage: cgImage, size: .zero)')
  s=s.replace('UIImage','NSImage').replace('Image(uiImage:', 'Image(nsImage:').replace('NSImage(cgImage: $0)','NSImage(cgImage: $0, size: .zero)')
 if name=='HubSettingsView':
  s=must_replace(s, '.alert("免责声明与使用条款", isPresented: $onlineDisclaimer) {\n                Button("取消", role: .cancel) {}\n                Button("已阅读并同意") { onlineInstall = true }\n            } message: { Text(LocalizedStringKey(OnlineInstall.disclaimer)) }', '.sheet(isPresented: $onlineDisclaimer) { MacOnlineTerms { onlineInstall = true; onlineDisclaimer = false } }', label=name)
  s=s.replace('UIColor','NSColor')
  s=block(s,'private struct SaveArchiveExporter:', '''private struct SaveArchiveExporter: View {
    let url: URL
    let done: () -> Void
    var body: some View { MacFilePanel(exportURL: url) { _ in done() } }
}''')
 if name=='ModManagerView':
  s=block(s,'private struct ModDocumentPicker:', '''private struct ModDocumentPicker: View {
    let folder: Bool
    let selected: (URL?) -> Void
    var body: some View { MacFilePanel(folder: folder) { selected($0.first) } }
}''')
 if name=='GameDetailView':
  s=must_replace(s, '            installationLabel = [item.name, group, mod.version].filter { !$0.isEmpty }.joined(separator: " · ")\n        } else {\n            installationLabel = item.name', '            installationLabel = [item.id, group, mod.version].filter { !$0.isEmpty }.joined(separator: " · ")\n        } else {\n            installationLabel = item.id', label=name)
  s=must_replace(s, '        let savesDir = library.savesDirectory(named: saveDirName)', '        let savesDir = MacPaths.saves(game: target, name: saveDirName, bootEntry: bootEntry, root: library.gamesDirectory.deletingLastPathComponent())', label=name)
  s=must_replace(s, '    private var currentGame: Game {\n        library.games.first(where: { $0.id == game.id }) ?? game\n    }', '    private var currentGame: Game {\n        let targetPath = game.url.standardizedFileURL.path\n        return library.games.first(where: { $0.url.standardizedFileURL.path == targetPath })\n            ?? library.games.first(where: { $0.id == game.id })\n            ?? game\n    }', label=name)
  s=must_replace(s, '        case saves(saveDirectoryName: String)', '        case saves(saveDirectoryName: String, savesDirectory: URL)', label=name)
  s=must_replace(s, '            case .saves(let name): return "saves:\\(name)"', '            case .saves(let name, let directory): return "saves:\\(name):\\(directory.path)"', label=name)
  s=must_replace(s, '                case .saves(let saveDirectoryName):\n                    SaveManagerView(game: active, saveDirectoryName: saveDirectoryName)', '                case .saves(let saveDirectoryName, let savesDirectory):\n                    SaveManagerView(game: active, saveDirectoryName: saveDirectoryName, directoryURL: savesDirectory)', label=name)
  s=must_replace(s, 'return "\\(item.name) · \\(displayBadge)"', 'return "\\(item.id) · \\(displayBadge)"', label=name)
  s=must_replace(s, 'activeDiskState?.instanceSummaries[game.id]?.installationLabel ?? game.name', 'activeDiskState?.instanceSummaries[game.id]?.installationLabel ?? game.id', label=name)
  s=must_replace(s, '''                        upscalingActionRow(for: active)
                        Divider()
                        if active.engine != .legacySystem3 {
                            action("手柄设置", "gamecontroller", .gamepad)
                            Divider()
                        }
                        action("触屏操作说明", "hand.tap", .touchGuide)''', '''                        upscalingActionRow(for: active)
                        if active.engine != .legacySystem3 {
                            Divider()
                            action("手柄设置", "gamecontroller", .gamepad)
                        }
#if !os(macOS)
                        Divider()
                        action("触屏操作说明", "hand.tap", .touchGuide)
#endif''', label=name)
 if name=='SaveManagerView':
  s=must_replace(s, '    let saveDirectoryName: String', '    let saveDirectoryName: String\n    var directoryURL: URL? = nil', label=name)
  s=must_replace(s, '''    private static func makeManager(
        game: Game,
        saveDirectoryName: String,
        config: ResolvedConfig
    ) -> SaveManager {''', '''    private static func makeManager(
        game: Game,
        saveDirectoryName: String,
        config: ResolvedConfig,
        directoryURL: URL? = nil
    ) -> SaveManager {''', label=name)
  s=must_replace(s, 'return SaveManager(\n            game: saveDirectoryName,','return SaveManager(\n            game: saveDirectoryName, directoryURL: directoryURL ?? MacPaths.saves(game: game, name: saveDirectoryName, bootEntry: config.bootEntry), documents: MacPaths.root,', label=name)
  s=must_replace(s, '        let cachedConfig = resolvedConfig', '        let cachedConfig = resolvedConfig\n        let explicitDir = directoryURL', label=name)
  s=must_replace(s, 'Self.makeManager(game: gameSnapshot, saveDirectoryName: dirName, config: config)', 'Self.makeManager(game: gameSnapshot, saveDirectoryName: dirName, config: config, directoryURL: explicitDir)', label=name)
  s=must_replace(s, 'Self.makeManager(game: game, saveDirectoryName: saveDirectoryName, config: config)', 'Self.makeManager(game: game, saveDirectoryName: saveDirectoryName, config: config, directoryURL: directoryURL)', label=name)
  s=must_replace(s, 'try SaveSyncFolder.resolveConflict(game: saveDirectoryName, path: path, keepLocal: true)', 'try SaveSyncFolder.resolveConflict(game: saveDirectoryName, path: path, keepLocal: true, localDirectory: saveManager.directory)', label=name)
  s=must_replace(s, 'try SaveSyncFolder.resolveConflict(game: saveDirectoryName, path: path, keepLocal: false)', 'try SaveSyncFolder.resolveConflict(game: saveDirectoryName, path: path, keepLocal: false, localDirectory: saveManager.directory)', label=name)
  s=must_replace(s, 'SaveSyncFolder.clearConflictsAfterLocalReplace(game: saveDirectoryName)', 'SaveSyncFolder.clearConflictsAfterLocalReplace(game: saveDirectoryName, localDirectory: saveManager.directory)', label=name)
  s=must_replace(s, 'let loadedConflicts = SaveSyncFolder.conflictedPaths(game: dirName)', 'let loadedConflicts = SaveSyncFolder.conflictedPaths(game: dirName, localDirectory: saveManager.directory)', label=name)
  s=block(s,'private struct SaveDocumentPicker:', '''private struct SaveDocumentPicker: View {
    let request: SavePickerRequest
    let selected: ([URL]) -> Void
    var body: some View {
        switch request.kind {
        case .exportFile(let url, _): MacFilePanel(exportURL: url, selected: selected)
        case .importFiles: MacFilePanel(multiple: true, selected: selected)
        default: MacFilePanel(folder: true, selected: selected)
        }
    }
}''')
 if name=='HubToolsView':
  assert 'MacPaths.caches' in s, 'HubToolsView must use MacPaths.caches on macOS'
  s=must_replace(s, 'iOS \\(UIDevice.current.systemVersion)','macOS \\(ProcessInfo.processInfo.operatingSystemVersionString)', label=name)
  s=block(s,'private struct ReportShareSheet:', '''private struct ReportShareSheet: View {
    let text: String
    @Environment(\\.dismiss) private var dismiss
    var body: some View { VStack { TextEditor(text: .constant(text)).frame(minWidth: 600, minHeight: 300); Button("拷貝報告") { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(text, forType: .string) }; Button("完成") { dismiss() } }.padding() }
}''')
  s=s.replace('UIViewRepresentable','NSViewRepresentable').replace('makeUIView','makeNSView').replace('updateUIView','updateNSView')
 if name == "HubSettingsView":
  s=must_replace(s, '    @AppStorage("hub.longPressCtrl") private var longPressCtrl = false', '#if !os(macOS)\n    @AppStorage("hub.longPressCtrl") private var longPressCtrl = false\n#endif', label=name)
  s=must_replace(s, '''                Section("操作") {
                    NavigationLink { TouchControlsGuideView(initialEngine: .system35) } label: {
                        HubActionLabel(title: "触屏操作说明", symbol: "hand.tap", navigates: false)
                    }
                    Button { gamepad = true } label: {
                        HubActionLabel(title: "手柄设置", symbol: "gamecontroller")
                    }.buttonStyle(.plain)
                    Toggle(padText("Long Press to Skip (Hold Ctrl)"), isOn: $longPressCtrl)
                }.listRowBackground(HubTheme.surface)''', '''                MacPrivacyShortcutSettings()
                Section("操作") {
#if !os(macOS)
                    NavigationLink { TouchControlsGuideView(initialEngine: .system35) } label: {
                        HubActionLabel(title: "触屏操作说明", symbol: "hand.tap", navigates: false)
                    }
#endif
                    Button { gamepad = true } label: {
                        HubActionLabel(title: "手柄设置", symbol: "gamecontroller")
                    }.buttonStyle(.plain)
#if !os(macOS)
                    Toggle(padText("Long Press to Skip (Hold Ctrl)"), isOn: $longPressCtrl)
#endif
                }.listRowBackground(HubTheme.surface)''', label=name)
 s=adapt_queue(name, s, block)
 s=adapt_review(name, s, block)
 s="\n".join(line.rstrip() for line in s.split("\n"))
 outputs[dst/f'{name}.swift'] = '// Adapted from ios/App/'+name+'.swift by macos/Scripts/port-pages.py\n'+s
for path, content in outputs.items(): path.write_text(content)
print('Ported',len(names),'upstream Swift files')
