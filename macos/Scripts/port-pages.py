#!/usr/bin/env python3
"""Reuse upstream SwiftUI pages; adapt only platform-specific presentation code."""
from pathlib import Path
import re
import runpy
from checked_replace import replace_required as required
adapt_queue = runpy.run_path(str(Path(__file__).with_name("queue-pages.py")))["adapt_queue"]
root=Path(__file__).resolve().parents[2]; dst=root/'macos/Shared';dst.mkdir(exist_ok=True)
names='LauncherView GameDetailView HubSettingsView HubTheme GameArtwork GameExecutableIcon LibraryEntries OnlineGameCatalog OnlineGameDetailView OnlineGameInstaller BackgroundActivity ModCatalog ModInstaller ModManagerModel ModManagerView ModOverlay ModReleaseDetail ModArchiveExtractor UncensoredPatch UncensoredPatchView SaveManager SaveManagerView SaveSync SaveZip GlobalSaveEditor GlobalSaveEditorView SaveEditorView ModifierBridge GamepadEditor GameDisplayScaleView HubToolsView TouchControlsGuideView UpdateCheck'.split()
def block(s,start,replacement):
 a=s.index(start); b=s.index('{',a); depth=1; i=b+1
 while depth:
  if s[i]=='{':depth+=1
  elif s[i]=='}':depth-=1
  i+=1
 return s[:a]+replacement+s[i:]
adapt_review = runpy.run_path(str(Path(__file__).with_name("review-pages.py")))["adapt_review"]
direct_shared = ['GameLibrary', 'LocalGameImport', 'LocalImportCleanup', 'GameDisplayScale', 'GamepadProfile', 'HubLanguage', 'HubLocalizedText', 'HubToolFiles', 'ArchiveExtractor', 'Iso9660Extractor', 'BackgroundActivity', 'GameExecutableIcon', 'LibraryEntries', 'OnlineGameInstaller', 'ModArchiveExtractor', 'ModOverlay', 'SaveZip', 'GlobalSaveEditor', 'UpdateCheck']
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
 s=s.replace('NavigationView {','NavigationStack {').replace('.tabViewStyle(.page(indexDisplayMode: .never))', '.tabViewStyle(.automatic)').replace('.tabViewStyle(.page(indexDisplayMode: .always))', '.tabViewStyle(.automatic)')
 if name in ['UncensoredPatchView', 'ModManagerView', 'SaveManagerView', 'GamepadEditor', 'SaveEditorView', 'GlobalSaveEditorView', 'HubSettingsView']:
  s=s.replace('.modifier(HubAppearanceModifier())', '.modifier(MacSheetSize()).modifier(HubAppearanceModifier())', 1)
 if name=='ModifierBridge':
  s='import Foundation\nimport CoreFoundation\nenum ModifierBridge {\n'+s[s.index('    static func readLocalSave'):]
  s=s.replace('guard let raw = modifier_api_read_local_save_summary(url.path) else { return [:] }\n        defer { free(raw) }\n        return parse(String(cString: raw))','return parse(MacEngineTool.text(["read-local", url.path]) ?? "{}")')
  s=s.replace('guard let raw = modifier_api_read_global_save_summary(global, collection) else { return [:] }\n        defer { free(raw) }\n        return parse(String(cString: raw))','return parse(MacEngineTool.text(["read-global", global, collection]) ?? "{}")')
  s=s.replace('modifier_api_write_global_save_mod(global, collection, json)','MacEngineTool.succeeded(["write-global", global, collection, json])').replace('modifier_api_write_local_save_mod(url.path, json)','MacEngineTool.succeeded(["write-local", url.path, json])')
 if name=='LauncherView':
  s=s.replace('@StateObject private var library = GameLibrary()', '@ObservedObject var library: GameLibrary')
  s=s.replace('init(pendingOpenURL: Binding<URL?> = .constant(nil)) {','init(library: GameLibrary, pendingOpenURL: Binding<URL?> = .constant(nil)) {\n        self.library = library')
  s=block(s,'struct FolderPicker:', '''struct FolderPicker: View {
    var contentTypes: [UTType] = [.folder]
    let selected: (URL) -> Void
    var body: some View { MacFilePanel(folder: contentTypes.contains(.folder), contentTypes: contentTypes) { urls in if let url = urls.first { selected(url) } } }
}''')
 if name=='HubTheme':
  s=s.replace('struct HubAppearanceModifier: ViewModifier {', 'struct HubAppearanceModifier: ViewModifier {\n    @AppStorage(HubLanguage.storageKey) private var selectedLanguage = HubLanguage.system.rawValue')
  s=s.replace('.environment(\\.hubThemeRevision, revision)', '.environment(\\.locale, (HubLanguage(rawValue: selectedLanguage) ?? .system).locale)\n            .environment(\\.hubThemeRevision, revision)')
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
  s=required(s, '    private let game: String', '    private let localParts: [String]\n    private let game: String')
  s=required(s, 'init(game: String, documents: URL, folder: URL,', 'init(game: String, documents: URL, folder: URL, directoryURL: URL? = nil,')
  s=required(s, 'self.documents = documents', 'self.documents = directoryURL?.deletingLastPathComponent() ?? documents\n        self.localParts = directoryURL.map { [$0.lastPathComponent] } ?? ["Saves", game]')
  s=required(s, 'local = documents.appendingPathComponent("Saves").appendingPathComponent(game)', 'local = directoryURL ?? documents.appendingPathComponent("Saves").appendingPathComponent(game)')
  # Replace only path use sites; the initializer's fallback must remain literal.
  s=required(s, 'checkedURL(["Saves", game]', 'checkedURL(localParts', count=3)
  s=required(s, 'let localPath = ["Saves", game] + parts', 'let localPath = localParts + parts', count=2)
  s=required(s, 'private static func make(game: String, folder: URL, documents: URL?, support: URL?)', 'private static func make(game: String, folder: URL, documents: URL?, support: URL?, directoryURL: URL? = nil)')
  s=required(s, 'let manager = SaveManager(game: game, documents: root, support: support) { _, _ in }\n        return SaveSync(game: game, documents: root, folder: folder, state: state(game: game, support: support)) { try manager.backup() }', 'let local = directoryURL ?? root.appendingPathComponent("Saves").appendingPathComponent(game)\n        let manager = SaveManager(game: game, directoryURL: local, documents: root, support: support) { _, _ in }\n        return SaveSync(game: game, documents: root, folder: folder, directoryURL: local, state: state(game: game, support: support, directoryURL: local)) { try manager.backup() }')
  s=required(s, 'static func sync(game: String, mode:', 'static func sync(game: String, directoryURL: URL? = nil, mode:')
  s=required(s, 'make(game: game, folder: folder, documents: documents, support: support).sync(mode: mode', 'make(game: game, folder: folder, documents: documents, support: support, directoryURL: directoryURL).sync(mode: mode')
  s=required(s, 'make(game: manager.game, folder: folder, documents: documents, support: support)', 'make(game: manager.game, folder: folder, documents: documents, support: support, directoryURL: manager.directory)', count=3)
  s=required(s, 'private static func state(game: String, support: URL?) -> URL {', 'private static func state(game: String, support: URL?, directoryURL: URL? = nil) -> URL {\n        let local = directoryURL ?? MacPaths.root.appendingPathComponent("Saves").appendingPathComponent(game)\n        let identity = SHA256.hash(data: Data(local.resolvingSymlinksInPath().path.utf8)).map { String(format: "%02x", $0) }.joined()')
  s=required(s, 'save_sync/\\(id)/\\(game).json', 'save_sync/\\(id)/\\(identity).json')
  s=required(s, 'static func conflictedPaths(game: String, support:', 'static func conflictedPaths(game: String, directoryURL: URL? = nil, support:')
  s=required(s, 'let stateURL = state(game: game, support: support)', 'let stateURL = state(game: game, support: support, directoryURL: directoryURL)')
  s=required(s, 'static func clearConflictsAfterLocalReplace(game: String, paths:', 'static func clearConflictsAfterLocalReplace(game: String, directoryURL: URL? = nil, paths:')
  s=required(s, 'static func resolveConflict(game: String, path:', 'static func resolveConflict(game: String, directoryURL: URL? = nil, path:')
  s=required(s, 'make(game: game, folder: folder, documents: documents, support: support)\n                .', 'make(game: game, folder: folder, documents: documents, support: support, directoryURL: directoryURL)\n                .', count=2)
 if name=='GamepadEditor':
  s=block(s, 'Section(header: Text(padText("Virtual Gamepad")))', 'Section { Text("macOS 使用滑鼠、鍵盤與實體手柄；手柄設定在下次啟動 System 4 遊戲時套用。其他引擎可使用遊戲內控制選單。") }')
 if name=='HubSettingsView':
  a=s.index('Text("在“文件”中進入') if 'Text("在“文件”中進入' in s else -1
  # Replace iOS-specific folder picker advice while preserving the settings page structure.
  import re
  s=re.sub(r'Text\("在“文件”.*?\)\n', 'Text("選擇 Finder 中的同步資料夾。啟動前雙向同步，遊戲結束後上傳；發生衝突時保留兩份，覆蓋前會備份。亦可使用 ZIP 匯入與匯出。")\n', s)
 if name=='SaveManager':
  s=required(s, 'init(game: String, documents:', 'init(game: String, directoryURL: URL? = nil, documents:')
  s=required(s, 'directory = (documents ??', 'directory = directoryURL ?? (documents ??')
 if name=='GameArtwork':
  s=s.replace('raw.preparingForDisplay() ?? raw', 'raw').replace('decoded.cgImage.map', 'decoded.cgImage(forProposedRect: nil, context: nil, hints: nil).map').replace('UIImage(cgImage: cgImage)', 'NSImage(cgImage: cgImage, size: .zero)')
  s=s.replace('UIImage','NSImage').replace('Image(uiImage:', 'Image(nsImage:').replace('NSImage(cgImage: $0)','NSImage(cgImage: $0, size: .zero)')
 if name=='HubSettingsView':
  s=s.replace('.alert("免责声明与使用条款", isPresented: $onlineDisclaimer) {\n                Button("取消", role: .cancel) {}\n                Button("已阅读并同意") { onlineInstall = true }\n            } message: { Text(LocalizedStringKey(OnlineInstall.disclaimer)) }', '.sheet(isPresented: $onlineDisclaimer) { MacOnlineTerms { onlineInstall = true; onlineDisclaimer = false } }')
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
 if name=='SaveManagerView':
  for method, hits in [('resolveConflict', 2), ('clearConflictsAfterLocalReplace', 2), ('conflictedPaths', 1)]:
   s=required(s, 'SaveSyncFolder.' + method + '(game: saveDirectoryName', 'SaveSyncFolder.' + method + '(game: saveDirectoryName, directoryURL: manager.directory', count=hits)
  s=s.replace('return SaveManager(\n            game: saveDirectoryName,','return SaveManager(\n            game: saveDirectoryName, directoryURL: MacPaths.saves(game: game, name: saveDirectoryName), documents: MacPaths.root,')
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
  s=required(s, 'HubCacheFiles(caches: FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0], games: games)', 'HubCacheFiles(caches: MacPaths.root.appendingPathComponent("Caches"), games: games, allowedRoot: MacPaths.root)')
  s=s.replace('iOS \\(UIDevice.current.systemVersion)','macOS \\(ProcessInfo.processInfo.operatingSystemVersionString)')
  s=block(s,'private struct ReportShareSheet:', '''private struct ReportShareSheet: View {
    let text: String
    @Environment(\\.dismiss) private var dismiss
    var body: some View { VStack { TextEditor(text: .constant(text)).frame(minWidth: 600, minHeight: 300); Button("拷貝報告") { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(text, forType: .string) }; Button("完成") { dismiss() } }.padding() }
}''')
  s=s.replace('UIViewRepresentable','NSViewRepresentable').replace('makeUIView','makeNSView').replace('updateUIView','updateNSView')
 if name in ['SaveManager','SaveSync']:
  s=s.replace('FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]','MacPaths.root').replace('files.urls(for: .documentDirectory, in: .userDomainMask)[0]','MacPaths.root')
 if name == "HubSettingsView":
  s=s.replace('Section("操作") {', 'MacPrivacyShortcutSettings()\n                Section("操作") {')
 s=adapt_queue(name, s, block)
 s=adapt_review(name, s, block)
 s="\n".join(line.rstrip() for line in s.split("\n"))
 outputs[dst/f'{name}.swift'] = ('// Adapted from ios/App/'+name+'.swift by macos/Scripts/port-pages.py\n'+s)
for path, content in outputs.items():
 path.write_text(content)
print('Ported',len(names),'upstream Swift files')
