#!/usr/bin/env python3
"""Reuse upstream SwiftUI pages; adapt only platform-specific presentation code."""
from pathlib import Path
import re
import runpy
adapt_queue = runpy.run_path(str(Path(__file__).with_name("queue-pages.py")))["adapt_queue"]
root=Path(__file__).resolve().parents[2]; dst=root/'macos/Shared';dst.mkdir(exist_ok=True)
names='LauncherView GameDetailView HubSettingsView HubTheme GameArtwork GameExecutableIcon LibraryEntries OnlineGameCatalog OnlineGameDetailView OnlineGameInstaller BackgroundActivity ModCatalog ModInstaller ModManagerModel ModManagerView ModOverlay ModReleaseDetail ModArchiveExtractor UncensoredPatch UncensoredPatchView SaveManager SaveManagerView SaveSync SaveZip GlobalSaveEditor GlobalSaveEditorView SaveEditorView ModifierBridge GamepadEditor GameDisplayScaleView HubToolsView TouchControlsGuideView UpdateCheck'.split()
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
  s='import Foundation\nimport CoreFoundation\nenum ModifierBridge {\n'+s[s.index('    static func readLocalSave'):]
  s=must_replace(s, 'guard let raw = modifier_api_read_local_save_summary(url.path) else { return [:] }\n        defer { free(raw) }\n        return parse(String(cString: raw))','return parse(MacEngineTool.text(["read-local", url.path]) ?? "{}")', label=name)
  s=must_replace(s, 'guard let raw = modifier_api_read_global_save_summary(global, collection) else { return [:] }\n        defer { free(raw) }\n        return parse(String(cString: raw))','return parse(MacEngineTool.text(["read-global", global, collection]) ?? "{}")', label=name)
  s=must_replace(s, 'modifier_api_write_global_save_mod(global, collection, json)','MacEngineTool.succeeded(["write-global", global, collection, json])', label=name)
  s=must_replace(s, 'modifier_api_write_local_save_mod(url.path, json)','MacEngineTool.succeeded(["write-local", url.path, json])', label=name)
 if name=='LauncherView':
  s=must_replace(s, '@StateObject private var library = GameLibrary()', '@ObservedObject var library: GameLibrary', label=name)
  s=must_replace(s, 'init(pendingOpenURL: Binding<URL?> = .constant(nil)) {','init(library: GameLibrary, pendingOpenURL: Binding<URL?> = .constant(nil)) {\n        self.library = library', label=name)
  s=block(s,'struct FolderPicker:', '''struct FolderPicker: View {
    var contentTypes: [UTType] = [.folder]
    let selected: (URL) -> Void
    var body: some View { MacFilePanel(folder: contentTypes.contains(.folder)) { urls in if let url = urls.first { selected(url) } } }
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
  s=must_replace(s, '    private static func make(game: String, folder: URL, documents: URL?, support: URL?) -> SaveSync {\n        let root = documents ?? MacPaths.root\n        let manager = SaveManager(game: game, documents: root, support: support) { _, _ in }\n        return SaveSync(game: game, documents: root, folder: folder, state: state(game: game, support: support)) { try manager.backup() }\n    }', '    private static func make(game: String, folder: URL, documents: URL?, support: URL?, localDirectory: URL? = nil) -> SaveSync {\n        let root = documents ?? MacPaths.root\n        let manager = SaveManager(game: game, directoryURL: localDirectory, documents: root, support: support) { _, _ in }\n        return SaveSync(game: game, documents: root, folder: folder, state: state(game: game, support: support), localDirectory: localDirectory) { try manager.backup() }\n    }', label=name)
  s=must_replace(s, '    @discardableResult static func sync(game: String, mode: SaveSync.Mode = .twoWay,\n                                       documents: URL? = nil, support: URL? = nil,\n                                       isCancelled: () -> Bool = { false }) throws -> SaveSync.Summary? {\n        guard !isCancelled() else { return nil }\n        return try withFolder { folder in\n            try make(game: game, folder: folder, documents: documents, support: support).sync(mode: mode, isCancelled: isCancelled)\n        }\n    }', '    @discardableResult static func sync(game: String, mode: SaveSync.Mode = .twoWay,\n                                       documents: URL? = nil, support: URL? = nil,\n                                       localDirectory: URL? = nil,\n                                       isCancelled: () -> Bool = { false }) throws -> SaveSync.Summary? {\n        guard !isCancelled() else { return nil }\n        return try withFolder { folder in\n            try make(game: game, folder: folder, documents: documents, support: support, localDirectory: localDirectory).sync(mode: mode, isCancelled: isCancelled)\n        }\n    }', label=name)
  s=must_replace(s, 'make(game: manager.game, folder: folder, documents: documents, support: support)', 'make(game: manager.game, folder: folder, documents: documents, support: support, localDirectory: manager.directory)', label=name)
 if name=='GamepadEditor':
  s=block(s, 'Section(header: Text(padText("Virtual Gamepad")))', 'Section { Text("macOS 使用滑鼠、鍵盤與實體手柄；手柄設定在下次啟動 System 4 遊戲時套用。其他引擎可使用遊戲內控制選單。") }')
 if name=='HubSettingsView':
  s=re.sub(r'Text\("在“文件”.*?\)\n', 'Text("選擇 Finder 中的同步資料夾。啟動前雙向同步，遊戲結束後上傳；發生衝突時保留兩份，覆蓋前會備份。亦可使用 ZIP 匯入與匯出。")\n', s)
 if name=='SaveManager':
  s=must_replace(s, 'init(game: String, documents:', 'init(game: String, directoryURL: URL? = nil, documents:', label=name)
  s=must_replace(s, 'directory = (documents ?? MacPaths.root).appendingPathComponent("Saves").appendingPathComponent(game)', 'directory = directoryURL ?? (documents ?? MacPaths.root).appendingPathComponent(MacPaths.saveComponents(name: game, root: documents ?? MacPaths.root).joined(separator: "/"))', label=name)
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
 if name=='SaveManagerView':
  s=must_replace(s, 'return SaveManager(\n            game: saveDirectoryName,','return SaveManager(\n            game: saveDirectoryName, directoryURL: MacPaths.saves(game: game, name: saveDirectoryName), documents: MacPaths.root,', label=name)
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
  s=must_replace(s, 'Section("操作") {', 'MacPrivacyShortcutSettings()\n                Section("操作") {', label=name)
 s=adapt_queue(name, s, block)
 s="\n".join(line.rstrip() for line in s.split("\n"))
 (dst/f'{name}.swift').write_text('// Adapted from ios/App/'+name+'.swift by macos/Scripts/port-pages.py\n'+s)
print('Ported',len(names),'upstream Swift files')
