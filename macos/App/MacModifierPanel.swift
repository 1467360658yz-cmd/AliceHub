import SwiftUI
import AppKit

/// App-level host for the in-game modifier so both game title-bar/hotkey requests
/// and launcher buttons work even when all library windows are closed or multiple exist.
@MainActor final class MacModifierWindowController: NSObject, NSWindowDelegate {
    static let shared = MacModifierWindowController()
    private var window: NSWindow?
    private var activeEntryID: String?
    private var pollTimer: Timer?
    private weak var model: MacLibrary?
    private var connecting = false

    func attach(model: MacLibrary) {
        self.model = model
        MacModifierClient.reloadGamepadHandler = { [weak self] editedGameID in
            Task { @MainActor in self?.reloadRunningGamepads(editedGameID: editedGameID) }
        }
        guard pollTimer == nil else { return }
        pollTimer = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in
            Task { @MainActor in self?.poll() }
        }
    }

    private func reloadRunningGamepads(editedGameID: String?) {
        guard let model else { return }
        let profiles = GamepadProfiles()
        var reloadedDirectories: Set<String> = []
        if let client = MacModifierClient.current,
           client.engine == "system4" || client.engine == "system35" {
            let entryGameID = model.sessions.entries
                .first { $0.visibilityDirectory?.standardizedFileURL == client.directory.standardizedFileURL }
                .flatMap { entry in model.games.first { $0.id == entry.id }?.game.id ?? entry.id }
            let targetGameID = entryGameID ?? editedGameID ?? client.gameID
            if editedGameID == nil || editedGameID == targetGameID {
                let json = profiles.active(targetGameID).engineJSON()
                MacModifierClient.sendCoalesced(key: "gamepad", op: "gamepad", ["json": json])
                reloadedDirectories.insert(client.directory.standardizedFileURL.path)
            }
        }
        for entry in model.sessions.entries {
            guard let dir = entry.visibilityDirectory,
                  !reloadedDirectories.contains(dir.standardizedFileURL.path),
                  let game = model.games.first(where: { $0.id == entry.id })?.game,
                  game.engine == .system4 || game.engine == .system3 else { continue }
            if let editedGameID, editedGameID != game.id { continue }
            let json = profiles.active(game.id).engineJSON()
            MacModifierClient.ioQueue.async {
                if let sessionClient = try? MacModifierClient.connect(directory: dir) {
                    _ = try? sessionClient.request("gamepad", ["json": json])
                }
            }
        }
    }

    private func poll() {
        guard let model else { return }
        if let activeID = activeEntryID, !model.sessions.entries.contains(where: { $0.id == activeID }) {
            close()
        }
        for entry in model.sessions.entries {
            guard let file = entry.visibilityDirectory?.appendingPathComponent("modifier-open"),
                  FileManager.default.fileExists(atPath: file.path) else { continue }
            try? FileManager.default.removeItem(at: file)
            open(entry: entry, model: model)
        }
    }

    func open(entry: MacGameSessions.Entry, model: MacLibrary) {
        if activeEntryID == entry.id, let window {
            NSApp.activate(ignoringOtherApps: true)
            window.makeKeyAndOrderFront(nil)
            return
        }
        guard !connecting, let directory = entry.visibilityDirectory else { return }
        connecting = true
        Task { @MainActor in
            defer { self.connecting = false }
            let connected: Result<MacModifierClient, Error> = await withCheckedContinuation { continuation in
                MacModifierClient.ioQueue.async {
                    do {
                        continuation.resume(returning: .success(try MacModifierClient.connect(directory: directory)))
                    } catch {
                        continuation.resume(returning: .failure(error))
                    }
                }
            }
            guard model.sessions.entries.contains(where: { $0.id == entry.id }) else { return }
            switch connected {
            case .success(let client):
                if self.window != nil { self.close() }
                MacModifierClient.current = client
                let gameID = model.games.first { $0.id == entry.id }?.game.id ?? entry.id
                ModifierBridge.beginSession(gameID: gameID, engine: client.engine)
                if client.engine == "system4" {
                    ModifierBridge.prepareForLaunch(gameID: gameID)
                } else if client.engine == "system35" {
                    ModifierBridge.setDisplayScaleGame(gameID, engine: .system35)
                } else {
                    ModifierBridge.clearDisplayScaleGame()
                }
                self.activeEntryID = entry.id
                let rootView = MacModifierWindowContent(client: client, gameID: gameID) { [weak self] in
                    self?.close()
                }
                let controller = NSHostingController(rootView: rootView)
                let panel = NSWindow(contentViewController: controller)
                panel.styleMask = [.titled, .closable, .resizable, .miniaturizable]
                panel.title = hubText("修改器") + " · " + entry.name
                panel.isReleasedWhenClosed = false
                panel.delegate = self
                panel.center()
                self.window = panel
                NSApp.activate(ignoringOtherApps: true)
                panel.makeKeyAndOrderFront(nil)
            case .failure:
                let message = macLocalized("遊戲已退出或暫停，請恢復遊戲後重新開啟修改器。")
                if NSApp.windows.contains(where: { $0.isVisible && $0.canBecomeMain }) {
                    model.error = message
                } else {
                    NSApp.activate(ignoringOtherApps: true)
                    let alert = NSAlert()
                    alert.messageText = macLocalized("執行失敗")
                    alert.informativeText = message
                    alert.runModal()
                }
            }
        }
    }

    func close() {
        let closing = window
        window = nil
        activeEntryID = nil
        MacModifierClient.current = nil
        ModifierBridge.endSession()
        closing?.delegate = nil
        closing?.close()
    }

    func windowWillClose(_ notification: Notification) {
        guard let closed = notification.object as? NSWindow, closed === window else { return }
        window = nil
        activeEntryID = nil
        MacModifierClient.current = nil
        ModifierBridge.endSession()
    }
}

private struct MacModifierWindowContent: View {
    let client: MacModifierClient
    let gameID: String
    let onDismiss: () -> Void
    @AppStorage(HubLanguage.storageKey) private var language = HubLanguage.system.rawValue

    var body: some View {
        MacModifierPanel(client: client, gameID: gameID, onDismiss: onDismiss)
            .environment(\.locale, (HubLanguage(rawValue: language) ?? .system).locale)
    }
}

struct MacModifierPanel: View {
    let client: MacModifierClient
    let gameID: String
    var onDismiss: () -> Void = {}
    @State private var failure = false
    @State private var speed = 100
    @State private var skip = false
    @State private var scale: GameDisplayScale?
    var body: some View {
        VStack(spacing: 0) {
            if client.engine == "system4" || client.engine == "system35" {
                HStack {
                    Toggle(macLocalized("Ctrl 快進"), isOn: Binding(get: { skip }, set: { skip = $0; MacModifierClient.sendAsync("skip", ["enabled": $0]) }))
                    Spacer()
                    Text(macLocalized("遊戲倍速") + " · " + String(format: "%.2f×", Double(speed) / 100))
                    Slider(value: Binding(get: { Double(speed) }, set: {
                        speed = Int($0)
                        MacModifierClient.sendCoalesced(key: "speed", op: "speed", ["speed": speed])
                        UserDefaults.standard.set(speed, forKey: "modifier.speed." + gameID)
                    }), in: 50...500, step: 1).frame(width: 200)

                }.padding()
                Divider()
            }
            ModifierView(dismiss: onDismiss, editScale: { _, value in scale = value })
        }
            .frame(width: min(900, (NSScreen.main?.visibleFrame.width ?? 1100) - 120), height: min(720, (NSScreen.main?.visibleFrame.height ?? 900) - 120))
            .task {
                guard client.engine == "system4" || client.engine == "system35" else { return }
                let controls: [String: Any]? = await withCheckedContinuation { continuation in
                    MacModifierClient.ioQueue.async {
                        continuation.resume(returning: try? client.request("getControls"))
                    }
                }
                if let controls {
                    speed = controls["speed"] as? Int ?? 100
                    skip = controls["skip"] as? Bool ?? false
                }
            }
            .onReceive(NotificationCenter.default.publisher(for: MacModifierClient.failure)) { note in
                if let source = note.object as? MacModifierClient {
                    if source === client { failure = true }
                } else {
                    failure = true
                }
            }
            .alert(hubText("执行失败"), isPresented: $failure) {
                Button(hubText("完成")) { onDismiss() }
            } message: { Text(macLocalized("遊戲已退出或暫停，請恢復遊戲後重新開啟修改器。")) }
            .sheet(item: $scale) { item in
                GameDisplayScaleEditor(scale: item, initialPercent: item.percent(for: gameID), live: true, preview: { value in
                    ModifierBridge.applyDisplayScale(for: gameID, preview: (item, value))
                }, finish: { value in
                    if let value { item.save(value, for: gameID) }
                    ModifierBridge.applyDisplayScale(for: gameID)
                    scale = nil
                })
                .frame(minWidth: 600, minHeight: 400)
                .modifier(HubAppearanceModifier())
                .interactiveDismissDisabled()
            }
    }
}
