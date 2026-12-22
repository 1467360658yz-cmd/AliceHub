import SwiftUI
import AppKit
import Combine

/// App-level host for the in-game modifier so both game title-bar/hotkey requests
/// and launcher buttons work even when all library windows are closed or multiple exist.
@MainActor final class MacModifierWindowController: NSObject, NSWindowDelegate {
    static let shared = MacModifierWindowController()
    static let quickSaveShortcutNotification = Notification.Name("AliceHub.ModifierQuickSaveShortcut")
    private var window: NSWindow?
    var panelWindow: NSWindow? { window }
    private var activeEntryID: String?
    private var pollTimer: Timer?
    private var keyMonitor: Any?
    private var sessionsSubscription: AnyCancellable?
    private weak var model: MacLibrary?
    private var connecting = false
    private var upscalerReloadTasks: [String: Task<Void, Never>] = [:]

    func attach(model: MacLibrary) {
        let modelChanged = self.model !== model
        self.model = model
        model.sessions.quitRequestHandler = { directory in
            MacModifierClient.sendQuit(directory: directory)
        }
        MacModifierClient.reloadGamepadHandler = { [weak self] editedGameID in
            Task { @MainActor in self?.reloadRunningGamepads(editedGameID: editedGameID) }
        }
        MacModifierClient.reloadUpscalerHandler = { [weak self] editedGameID, config in
            Task { @MainActor in self?.reloadRunningUpscaler(gameID: editedGameID, config: config) }
        }
        MacModifierClient.closeGameHandler = { [weak self] client in
            Task { @MainActor in
                guard let self, let model = self.model else {
                    MacModifierClient.postFailure(client)
                    return
                }
                let directory = client.directory.standardizedFileURL
                guard let entry = model.sessions.entries.first(where: {
                    $0.visibilityDirectory?.standardizedFileURL == directory
                }) else {
                    MacModifierClient.postFailure(client)
                    return
                }
                model.stop(entry.id)
            }
        }
        guard modelChanged || sessionsSubscription == nil else { return }
        sessionsSubscription = model.sessions.$entries.sink { [weak self] entries in
            self?.syncPolling(entries: entries)
        }
    }

    private func syncPolling(entries: [MacGameSessions.Entry]) {
        poll(entries: entries)
        if entries.isEmpty {
            pollTimer?.invalidate()
            pollTimer = nil
        } else if pollTimer == nil {
            pollTimer = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in
                Task { @MainActor in self?.poll() }
            }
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

    private func reloadRunningUpscaler(gameID: String, config: [String: Any]) {
        guard let model else { return }
        var reloadedDirectories: Set<String> = []
        if let client = MacModifierClient.current,
           client.engine == "system4" || client.engine == "system35" {
            let entryGameID = model.sessions.entries
                .first { $0.visibilityDirectory?.standardizedFileURL == client.directory.standardizedFileURL }
                .flatMap { entry in model.games.first { $0.id == entry.id }?.game.id ?? entry.id }
            let targetGameID = entryGameID ?? client.gameID
            if targetGameID == gameID {
                MacModifierClient.setUpscaler(config)
                reloadedDirectories.insert(client.directory.standardizedFileURL.path)
            }
        }
        for entry in model.sessions.entries {
            guard let dir = entry.visibilityDirectory,
                  !reloadedDirectories.contains(dir.standardizedFileURL.path),
                  let game = model.games.first(where: { $0.id == entry.id })?.game,
                  game.id == gameID,
                  game.engine == .system4 || game.engine == .system3 else { continue }
            let entryKey = entry.id
            upscalerReloadTasks[entryKey]?.cancel()
            upscalerReloadTasks[entryKey] = Task { @MainActor [weak self] in
                try? await Task.sleep(nanoseconds: 25_000_000)
                guard !Task.isCancelled else { return }
                self?.upscalerReloadTasks.removeValue(forKey: entryKey)
                MacModifierClient.ioQueue.async {
                    if let sessionClient = try? MacModifierClient.connect(directory: dir),
                       sessionClient.engine == "system4" || sessionClient.engine == "system35" {
                        _ = try? sessionClient.request("setUpscaler", ["config": config])
                    }
                }
            }
        }
    }

    private func poll() {
        guard let model else {
            pollTimer?.invalidate()
            pollTimer = nil
            return
        }
        poll(entries: model.sessions.entries)
    }

    private func poll(entries: [MacGameSessions.Entry]) {
        guard let model else { return }
        if let activeID = activeEntryID, !entries.contains(where: { $0.id == activeID }) {
            close()
        }
        for entry in entries {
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
                let fontID = CustomFontStore(documents: model.root).activeFontID(for: gameID)
                ModifierBridge.beginSession(gameID: gameID, engine: client.engine, fontID: fontID)
                if client.engine == "system4" {
                    ModifierBridge.prepareForLaunch(gameID: gameID, fontID: fontID)
                } else if client.engine == "system35" {
                    ModifierBridge.setDisplayScaleGame(gameID, engine: .system35, fontID: fontID)
                } else {
                    ModifierBridge.clearDisplayScaleGame()
                }
                self.activeEntryID = entry.id
                let rootView = MacModifierWindowContent(client: client, gameID: gameID, gameTitle: entry.name) { [weak self] in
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
                self.installQuickSaveKeyMonitor(for: client)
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

    private func installQuickSaveKeyMonitor(for client: MacModifierClient) {
        removeQuickSaveKeyMonitor()
        guard client.engine == "system4" else { return }
        keyMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self, weak client] event in
            guard !event.isARepeat,
                  event.modifierFlags.intersection([.command, .control, .option, .shift]).isEmpty,
                  let scalar = event.charactersIgnoringModifiers?.unicodeScalars.first?.value,
                  scalar == UInt32(NSF5FunctionKey) || scalar == UInt32(NSF7FunctionKey),
                  Thread.isMainThread else {
                return event
            }
            let isLoad = (scalar == UInt32(NSF7FunctionKey))
            let handled: Bool = MainActor.assumeIsolated {
                guard let self, let client,
                      let panel = self.window,
                      panel.isKeyWindow,
                      panel.attachedSheet == nil,
                      !(panel.firstResponder is NSText) else {
                    return false
                }
                NotificationCenter.default.post(
                    name: Self.quickSaveShortcutNotification,
                    object: client,
                    userInfo: ["isLoad": isLoad]
                )
                return true
            }
            return handled ? nil : event
        }
    }

    private func removeQuickSaveKeyMonitor() {
        if let monitor = keyMonitor {
            NSEvent.removeMonitor(monitor)
            keyMonitor = nil
        }
    }

    func close() {
        removeQuickSaveKeyMonitor()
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
        removeQuickSaveKeyMonitor()
        window = nil
        activeEntryID = nil
        MacModifierClient.current = nil
        ModifierBridge.endSession()
    }
}

private struct MacModifierWindowContent: View {
    let client: MacModifierClient
    let gameID: String
    let gameTitle: String
    let onDismiss: () -> Void
    @AppStorage(HubLanguage.storageKey) private var language = HubLanguage.system.rawValue

    var body: some View {
        MacModifierPanel(client: client, gameID: gameID, gameTitle: gameTitle, onDismiss: onDismiss)
            .environment(\.locale, (HubLanguage(rawValue: language) ?? .system).locale)
    }
}

struct MacModifierPanel: View {
    let client: MacModifierClient
    let gameID: String
    var gameTitle: String = ""
    var onDismiss: () -> Void = {}
    @State private var failure = false
    @State private var speed = 100
    @State private var skip = false
    @State private var scale: GameDisplayScale?
    @State private var capturingScreenshot = false
    @State private var lastScreenshotURL: URL?
    @State private var toastRevealURL: URL?
    @State private var quickSaveBusy = false
    @State private var screenshotToast: String?
    @State private var screenshotToastIsError = false
    @State private var toastDismissTask: Task<Void, Never>?

    private var resolvedGameTitle: String {
        let trimmed = gameTitle.trimmingCharacters(in: .whitespacesAndNewlines)
        if !trimmed.isEmpty { return trimmed }
        let leaf = URL(fileURLWithPath: gameID).lastPathComponent
        return leaf.isEmpty ? "Game" : leaf
    }

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 12) {
                if client.engine == "system4" || client.engine == "system35" {
                    Toggle(macLocalized("Ctrl 快進"), isOn: Binding(get: { skip }, set: { skip = $0; MacModifierClient.sendAsync("skip", ["enabled": $0]) }))
                    Spacer()
                    Text(macLocalized("遊戲倍速") + " · " + String(format: "%.2f×", Double(speed) / 100))
                    Slider(value: Binding(get: { Double(speed) }, set: {
                        speed = Int($0)
                        MacModifierClient.sendCoalesced(key: "speed", op: "speed", ["speed": speed])
                        UserDefaults.standard.set(speed, forKey: "modifier.speed." + gameID)
                    }), in: 50...500, step: 1).frame(width: 180)
                } else {
                    Spacer()
                }
                Button {
                    takeCleanScreenshot()
                } label: {
                    if capturingScreenshot {
                        HStack(spacing: 6) {
                            ProgressView().controlSize(.small)
                            Text(macLocalized("正在截圖…"))
                        }
                    } else {
                        Label(macLocalized("一鍵純淨截圖"), systemImage: "camera.fill")
                    }
                }
                .buttonStyle(.borderedProminent)
                .controlSize(.small)
                .disabled(capturingScreenshot)
                Button {
                    revealScreenshotFolderInFinder()
                } label: {
                    Image(systemName: "folder")
                }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .help(macLocalized("開啟截圖資料夾"))
                .accessibilityLabel(macLocalized("開啟截圖資料夾"))
            }
            .padding(.horizontal)
            .padding(.vertical, 10)
            Divider()
            ModifierView(dismiss: onDismiss, editScale: { _, value in scale = value })
        }
            .overlay(alignment: .bottom) {
                if let toast = screenshotToast {
                    HStack(spacing: 8) {
                        Image(systemName: screenshotToastIsError ? "exclamationmark.triangle.fill" : "checkmark.circle.fill")
                            .foregroundColor(screenshotToastIsError ? .white : .green)
                        Text(toast)
                            .font(.callout.weight(.medium))
                            .foregroundColor(.white)
                            .lineLimit(2)
                            .truncationMode(.middle)
                        if let revealURL = toastRevealURL {
                            Button {
                                revealScreenshotInFinder(revealURL)
                            } label: {
                                Label(macLocalized("在 Finder 中顯示"), systemImage: "folder")
                            }
                            .buttonStyle(.bordered)
                            .tint(.white)
                            .controlSize(.small)
                        }
                    }
                    .padding(.horizontal, 14)
                    .padding(.vertical, 8)
                    .background(
                        RoundedRectangle(cornerRadius: 12, style: .continuous)
                            .fill(screenshotToastIsError ? Color.red.opacity(0.88) : Color.black.opacity(0.82))
                    )
                    .overlay(
                        RoundedRectangle(cornerRadius: 12, style: .continuous)
                            .stroke(Color.white.opacity(0.2), lineWidth: 0.5)
                    )
                    .shadow(radius: 6)
                    .padding(.bottom, 16)
                    .padding(.horizontal, 24)
                    .allowsHitTesting(toastRevealURL != nil)
                    .transition(.opacity)
                }
            }
            .frame(width: min(900, (NSScreen.main?.visibleFrame.width ?? 1100) - 120), height: min(720, (NSScreen.main?.visibleFrame.height ?? 900) - 120))
            .onDisappear {
                toastDismissTask?.cancel()
            }
            .onReceive(NotificationCenter.default.publisher(for: MacModifierWindowController.quickSaveShortcutNotification)) { note in
                guard let source = note.object as? MacModifierClient, source === client,
                      let isLoad = note.userInfo?["isLoad"] as? Bool else { return }
                performQuickSaveShortcut(isLoad: isLoad)
            }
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

    private func takeCleanScreenshot() {
        guard !capturingScreenshot else { return }
        capturingScreenshot = true
        let targetClient = client
        let title = resolvedGameTitle
        Task { @MainActor in
            let result = await targetClient.takeCleanScreenshot(gameTitle: title)
            capturingScreenshot = false
            if result.ok {
                let fileName = result.fileName ?? ""
                let savedURL = result.path.flatMap { $0.isEmpty ? nil : URL(fileURLWithPath: $0) }
                if let savedURL {
                    lastScreenshotURL = savedURL
                }
                let msg = fileName.isEmpty
                    ? macLocalized("純淨截圖已儲存")
                    : macLocalized("純淨截圖已儲存") + " · " + fileName
                showToast(msg, isError: false, revealURL: savedURL)
            } else {
                let detail = result.error.map { " (\($0))" } ?? ""
                showToast(macLocalized("純淨截圖失敗") + detail, isError: true)
            }
        }
    }

    private func revealScreenshotInFinder(_ url: URL) {
        if FileManager.default.fileExists(atPath: url.path) {
            NSWorkspace.shared.activateFileViewerSelecting([url])
        } else {
            revealScreenshotFolderInFinder()
        }
    }

    private func revealScreenshotFolderInFinder() {
        if let last = lastScreenshotURL, FileManager.default.fileExists(atPath: last.path) {
            NSWorkspace.shared.activateFileViewerSelecting([last])
            return
        }
        if let dir = MacModifierClient.defaultScreenshotsDirectory() {
            try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
            NSWorkspace.shared.open(dir)
        }
    }

    @MainActor
    private func performQuickSaveShortcut(isLoad: Bool) {
        guard client.engine == "system4", !quickSaveBusy else { return }
        quickSaveBusy = true
        let targetClient = client
        let op = isLoad ? "quicksaveLoad" : "quicksaveSave"
        Task { @MainActor in
            let raw: String? = await withCheckedContinuation { continuation in
                MacModifierClient.ioQueue.async {
                    let json = (try? targetClient.request(op, ["slot": 1], timeout: 12.0))?["json"] as? String
                    continuation.resume(returning: json)
                }
            }
            quickSaveBusy = false
            let result = QuickSaveResult.parse(raw, fallbackSlot: 1)
            if result.ok {
                showToast(
                    isLoad ? macLocalized("已讀取即時存檔 (槽位 1)") : macLocalized("已即時存檔 (槽位 1)"),
                    isError: false
                )
            } else {
                let reason: String
                switch result.error {
                case "slot_empty": reason = macLocalized("槽位 1 為空")
                case "movie_playing": reason = macLocalized("影片播放期間無法即時存檔")
                case "ain_mismatch": reason = macLocalized("該存檔與目前遊戲版本不符")
                case "timeout", "busy": reason = macLocalized("遊戲正忙，請稍後重試")
                default: reason = isLoad ? macLocalized("即時讀檔失敗") : macLocalized("即時存檔失敗")
                }
                showToast(reason, isError: true)
            }
        }
    }

    @MainActor
    private func showToast(_ message: String, isError: Bool, revealURL: URL? = nil) {
        toastDismissTask?.cancel()
        withAnimation(.easeOut(duration: 0.15)) {
            screenshotToast = message
            screenshotToastIsError = isError
            toastRevealURL = revealURL
        }
        let durationNs: UInt64 = revealURL != nil ? 4_500_000_000 : 2_500_000_000
        toastDismissTask = Task { @MainActor in
            try? await Task.sleep(nanoseconds: durationNs)
            guard !Task.isCancelled else { return }
            withAnimation(.easeIn(duration: 0.2)) {
                screenshotToast = nil
                toastRevealURL = nil
            }
        }
    }
}
