import SwiftUI
import AppKit

@main struct AliceHubMacApp: App {
    @ObservedObject private var privacy = MacPrivacyMode.shared
    @StateObject private var model = MacLibrary()
    @AppStorage(HubLanguage.storageKey) private var language = HubLanguage.system.rawValue
    @NSApplicationDelegateAdaptor(MacAppDelegate.self) private var delegate
    @State private var modifierEntry: MacGameSessions.Entry?
    init() { MacPreferences.migrate() }
    private func openModifier(_ entry: MacGameSessions.Entry) {
        guard modifierEntry == nil, let directory = entry.visibilityDirectory else { return }
        do {
            let client = try MacModifierClient.connect(directory: directory)
            MacModifierClient.current = client
            let gameID = model.games.first { $0.id == entry.id }?.game.id ?? entry.id
            ModifierBridge.prepareForLaunch(gameID: gameID)
            modifierEntry = entry
            NSApp.activate(ignoringOtherApps: true)
            NSApp.windows.first(where: { $0.canBecomeMain })?.makeKeyAndOrderFront(nil)
        } catch { model.error = macLocalized("遊戲已退出或暫停，請恢復遊戲後重新開啟修改器。") }
    }
    var body: some Scene {
        WindowGroup {
            LauncherView(library: model.library)
                .environmentObject(model.sessions)
                .environment(\.locale, (HubLanguage(rawValue: language) ?? .system).locale)
                .frame(minWidth: 900, minHeight: 640)
                .onAppear { delegate.model = model; MacPrivacyMode.shared.model = model; MacPrivacyMode.shared.register(); DownloadQueue.shared.configure(library: model.library, isGameRunning: { model.runningID != nil }); model.library.macLaunch = { game in
                    if DownloadQueue.shared.containsTarget(game.url) { model.error = macLocalized("此遊戲有補丁或 MOD 任務，請先完成或取消。") }
                    else { model.launch(MacGame(game: game)) }
                } }
                .safeAreaInset(edge: .bottom) { DownloadQueueBar() }
                .safeAreaInset(edge: .bottom) {
                    if !model.sessions.entries.isEmpty {
                        ScrollView(.horizontal, showsIndicators: true) {
                            HStack(spacing: 8) {
                                ForEach(model.sessions.entries) { entry in
                                    HStack(spacing: 10) {
                                        Button { MacPrivacyMode.shared.restore(gameID: entry.id) } label: {
                                            Label(entry.name, systemImage: "gamecontroller.fill")
                                        }
                                            .buttonStyle(.plain)
                                            .help(macLocalized("恢復並顯示遊戲"))
                                            .font(.callout.weight(.medium))
                                            .lineLimit(1)
                                            .fixedSize(horizontal: true, vertical: false)
                                        if model.games.first(where: { $0.id == entry.id })?.game.engine != .legacySystem3 {
                                            Button { openModifier(entry) } label: { Image(systemName: "slider.horizontal.3") }
                                                .buttonStyle(.plain).help(hubText("修改器")).accessibilityLabel(hubText("修改器"))
                                        }
                                        Button { model.stop(entry.id) } label: {
                                            Image(systemName: "xmark.circle.fill")
                                                .foregroundStyle(.secondary)
                                        }
                                        .buttonStyle(.plain)
                                        .help(macLocalized("結束遊戲") + " · " + entry.name)
                                        .accessibilityLabel(macLocalized("結束遊戲") + " · " + entry.name)
                                    }
                                    .padding(.horizontal, 12)
                                    .padding(.vertical, 8)
                                    .background(Color.primary.opacity(0.05), in: RoundedRectangle(cornerRadius: 8))
                                }
                            }
                            .padding(.horizontal, 16)
                            .padding(.vertical, 8)
                        }
                        .fixedSize(horizontal: false, vertical: true)
                        .background(.bar)
                    }
                }
                .onReceive(Timer.publish(every: 0.25, on: .main, in: .common).autoconnect()) { _ in
                    if let entry = modifierEntry, !model.sessions.entries.contains(where: { $0.id == entry.id }) { modifierEntry = nil }
                    for entry in model.sessions.entries {
                        guard let file = entry.visibilityDirectory?.appendingPathComponent("modifier-open"), FileManager.default.fileExists(atPath: file.path) else { continue }
                        try? FileManager.default.removeItem(at: file)
                        if modifierEntry == nil { openModifier(entry) }
                    }
                }
                .sheet(item: $modifierEntry, onDismiss: { MacModifierClient.current = nil; ModifierBridge.clearDisplayScaleGame() }) { entry in
                    if let client = MacModifierClient.current {
                        MacModifierPanel(client: client, gameID: model.games.first { $0.id == entry.id }?.game.id ?? entry.id)
                            .environment(\.locale, (HubLanguage(rawValue: language) ?? .system).locale)
                    }
                }
                .alert(macLocalized("執行失敗"), isPresented: Binding(get: { model.error != nil }, set: { if !$0 { model.error = nil } })) { Button(macLocalized("好")) { model.error = nil } } message: { Text(model.error ?? "") }
        }.defaultSize(width: 1180, height: 780)
        .commands {
            CommandGroup(after: .appVisibility) {
                Button(macLocalized("隱藏並暫停全部遊戲")) { MacPrivacyMode.shared.toggle() }.disabled(!privacy.shortcutAvailable || privacy.recording)
            }
        }
        Settings { HubSettingsView(games: model.library.gamesDirectory).environmentObject(model.sessions).environment(\.locale, (HubLanguage(rawValue: language) ?? .system).locale).frame(width: 720, height: 700) }
    }
}
@MainActor final class MacAppDelegate: NSObject, NSApplicationDelegate {
    weak var model: MacLibrary?
    private var terminating = false
    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool { if MacPrivacyMode.shared.hidden { MacPrivacyMode.shared.restore() }; return true }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        if terminating { return .terminateLater }
        if model?.library.launching == true { return .terminateCancel }
        if HubTransferActivity.isActive || DownloadQueue.shared.records.contains(where: { $0.state == .running || $0.state == .stopping }) || model?.library.importing == true {
            let alert = NSAlert(); alert.messageText = macLocalized("檔案傳輸仍在進行"); alert.informativeText = macLocalized("請在下載隊列暫停任務，或等下載／匯入完成後再結束。縮小或關閉視窗可繼續背景下載。"); alert.runModal(); return .terminateCancel
        }
        if model?.runningID != nil {
            let alert = NSAlert(); alert.messageText = macLocalized("結束所有遊戲並離開？"); alert.addButton(withTitle: macLocalized("取消")); alert.addButton(withTitle: macLocalized("結束"))
            if alert.runModal() != .alertSecondButtonReturn { return .terminateCancel }
            terminating = true
            model?.lastSyncError = nil
            model?.stop()
            Task { @MainActor in
                // Termination handlers enqueue upload before removing the final transfer token.
                while self.model?.isRunning == true || (self.model?.pendingUploads ?? 0) > 0 || HubTransferActivity.isActive {
                    try? await Task.sleep(nanoseconds: 100_000_000)
                }
                self.terminating = false
                if let error = self.model?.lastSyncError {
                    let alert = NSAlert(); alert.messageText = macLocalized("存檔同步未完成"); alert.informativeText = error
                    alert.runModal()
                    sender.reply(toApplicationShouldTerminate: false)
                } else { sender.reply(toApplicationShouldTerminate: true) }
            }
            return .terminateLater
        }
        return .terminateNow
    }
}
