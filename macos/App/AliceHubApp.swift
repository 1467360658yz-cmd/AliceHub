import SwiftUI
import AppKit

@main struct AliceHubMacApp: App {
    @StateObject private var model = MacLibrary()
    @AppStorage(HubLanguage.storageKey) private var language = HubLanguage.system.rawValue
    @NSApplicationDelegateAdaptor(MacAppDelegate.self) private var delegate
    var body: some Scene {
        WindowGroup {
            LauncherView(library: model.library)
                .environment(\.locale, (HubLanguage(rawValue: language) ?? .system).locale)
                .frame(minWidth: 900, minHeight: 640)
                .onAppear { delegate.model = model; MacPrivacyMode.shared.model = model; MacPrivacyMode.shared.register(); DownloadQueue.shared.configure(library: model.library, isGameRunning: { model.runningID != nil }); model.library.macLaunch = { game in
                    if DownloadQueue.shared.containsTarget(game.url) { model.error = macText("此遊戲有補丁或 MOD 任務，請先完成或取消。", "Finish or cancel this game’s queued patch or MOD before launching.") }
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
                                            .help("恢復並顯示遊戲")
                                            .font(.callout.weight(.medium))
                                            .lineLimit(1)
                                            .fixedSize(horizontal: true, vertical: false)
                                        Button { model.stop(entry.id) } label: {
                                            Image(systemName: "xmark.circle.fill")
                                                .foregroundStyle(.secondary)
                                        }
                                        .buttonStyle(.plain)
                                        .help(macText("結束遊戲", "Stop game") + " · " + entry.name)
                                        .accessibilityLabel(macText("結束遊戲", "Stop game") + " · " + entry.name)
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
                .alert("執行失敗", isPresented: Binding(get: { model.error != nil }, set: { if !$0 { model.error = nil } })) { Button("好") { model.error = nil } } message: { Text(model.error ?? "") }
        }.defaultSize(width: 1180, height: 780)
        .commands {
            CommandGroup(after: .appVisibility) {
                Button("隱藏並暫停全部遊戲") { MacPrivacyMode.shared.toggle() }
            }
        }
        Settings { HubSettingsView(games: model.library.gamesDirectory).environment(\.locale, (HubLanguage(rawValue: language) ?? .system).locale).frame(width: 720, height: 700) }
    }
}
@MainActor final class MacAppDelegate: NSObject, NSApplicationDelegate {
    weak var model: MacLibrary?
    private var terminating = false

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool { MacPrivacyMode.shared.restore(); return true }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        if terminating { return .terminateLater }
        if HubTransferActivity.isActive || DownloadQueue.shared.records.contains(where: { $0.state == .running || $0.state == .stopping }) || model?.library.importing == true || model?.library.launching == true {
            let alert = NSAlert(); alert.messageText = "檔案傳輸仍在進行"; alert.informativeText = "請在下載隊列暫停任務，或等下載／匯入完成後再結束。縮小或關閉視窗可繼續背景下載。"; alert.runModal(); return .terminateCancel
        }
        guard let model, model.runningID != nil else { return .terminateNow }
        let alert = NSAlert(); alert.messageText = "結束所有遊戲並離開？"; alert.addButton(withTitle: "取消"); alert.addButton(withTitle: "結束")
        if alert.runModal() != .alertSecondButtonReturn { return .terminateCancel }
        terminating = true
        model.stop()
        waitForShutdownAndUploads(model: model, application: sender, deadline: Date().addingTimeInterval(5))
        return .terminateLater
    }

    private func waitForShutdownAndUploads(model: MacLibrary, application: NSApplication, deadline: Date) {
        if !model.sessions.entries.isEmpty && Date() < deadline {
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.1) { [weak self] in
                Task { @MainActor in
                    self?.waitForShutdownAndUploads(model: model, application: application, deadline: deadline)
                }
            }
            return
        }
        // Every exited session has already enqueued its post-game upload onto SaveSyncFolder's
        // serial queue inside terminationHandler's main-queue callback, so this barrier completes
        // only after all queued uploads finish.
        SaveSyncFolder.enqueue {
            DispatchQueue.main.async {
                application.reply(toApplicationShouldTerminate: true)
            }
        }
    }
}
