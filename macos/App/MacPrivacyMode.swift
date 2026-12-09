import AppKit
import Carbon
import SwiftUI

// A registered hot key remains available while the launcher is hidden.
@MainActor final class MacPrivacyMode: ObservableObject {
    static let shared = MacPrivacyMode()
    weak var model: MacLibrary?
    private var hotKey: EventHotKeyRef?
    private var handler: EventHandlerRef?
    @Published private(set) var hidden = false
    @Published private(set) var shortcutAvailable = false
    private var transition = false
    private var hiddenApps: [NSRunningApplication] = []
    private var previousApp: NSRunningApplication?

    @Published var shortcutLabel = UserDefaults.standard.string(forKey: "hub.privacy.label") ?? "⌃⌥⌘H"
    @Published var recording = false
    @Published var shortcutError: String?
    private var monitor: Any?
    private var keyCode: UInt32 { UInt32(UserDefaults.standard.object(forKey: "hub.privacy.key") as? Int ?? kVK_ANSI_H) }
    private var modifiers: UInt32 { UInt32(UserDefaults.standard.object(forKey: "hub.privacy.modifiers") as? Int ?? (controlKey | optionKey | cmdKey)) }

    func reloadPreferences() {
        shortcutLabel = UserDefaults.standard.string(forKey: "hub.privacy.label") ?? "⌃⌥⌘H"
    }

    func register() {
        reloadPreferences()
        if handler == nil {
            var spec = EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
            InstallEventHandler(GetApplicationEventTarget(), { _, _, _ in
                Task { @MainActor in MacPrivacyMode.shared.toggle() }
                return noErr
            }, 1, &spec, nil, &handler)
        }
        guard hotKey == nil, !recording else { return }
        if install(keyCode, modifiers) != noErr { shortcutError = macLocalized("快捷鍵已被佔用，請重新設定。"); model?.error = shortcutError }
    }
    private func install(_ key: UInt32, _ mods: UInt32) -> OSStatus {
        let result = RegisterEventHotKey(key, mods, EventHotKeyID(signature: 0x414C4842, id: 1), GetApplicationEventTarget(), 0, &hotKey)
        shortcutAvailable = result == noErr && handler != nil
        return result
    }
    private func unregister() { if let hotKey { UnregisterEventHotKey(hotKey) }; hotKey = nil; shortcutAvailable = false }
    func beginRecording() {
        guard !recording else { return }
        unregister(); recording = true; shortcutError = nil
        monitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { event in
            Task { @MainActor in self.capture(event) }
            return nil
        }
    }
    func cancelRecording() {
        if let monitor { NSEvent.removeMonitor(monitor) }; monitor = nil
        recording = false; register()
    }
    private func capture(_ event: NSEvent) {
        guard recording, !event.isARepeat else { return }
        if event.keyCode == UInt16(kVK_Escape) { cancelRecording(); return }
        let flags = event.modifierFlags.intersection(.deviceIndependentFlagsMask)
        guard !flags.intersection([.command, .control, .option]).isEmpty else { shortcutError = macLocalized("請至少搭配 Command、Control 或 Option。"); return }
        var mods: UInt32 = 0
        if flags.contains(.control) { mods |= UInt32(controlKey) }
        if flags.contains(.option) { mods |= UInt32(optionKey) }
        if flags.contains(.shift) { mods |= UInt32(shiftKey) }
        if flags.contains(.command) { mods |= UInt32(cmdKey) }
        let special: [UInt16: String] = [36:"Return",48:"Tab",49:"Space",51:"Delete",123:"←",124:"→",125:"↓",126:"↑"]
        let key = special[event.keyCode] ?? event.charactersIgnoringModifiers?.uppercased() ?? "Key \(event.keyCode)"
        let label = (flags.contains(.control) ? "⌃" : "") + (flags.contains(.option) ? "⌥" : "") + (flags.contains(.shift) ? "⇧" : "") + (flags.contains(.command) ? "⌘" : "") + key
        saveShortcut(UInt32(event.keyCode), mods, label)
    }
    func resetShortcut() { unregister(); saveShortcut(UInt32(kVK_ANSI_H), UInt32(controlKey | optionKey | cmdKey), "⌃⌥⌘H") }
    private func saveShortcut(_ key: UInt32, _ mods: UInt32, _ label: String) {
        unregister()
        guard install(key, mods) == noErr else {
            shortcutError = macLocalized("此組合鍵已被佔用，原快捷鍵未變更。")
            cancelRecording(); return
        }
        UserDefaults.standard.set(Int(key), forKey: "hub.privacy.key")
        UserDefaults.standard.set(Int(mods), forKey: "hub.privacy.modifiers")
        UserDefaults.standard.set(label, forKey: "hub.privacy.label")
        shortcutLabel = label; shortcutError = nil
        cancelRecording()
    }

    func toggle() {
        guard !transition, let model else { return }
        if hidden { restore(); return }
        guard shortcutAvailable else { model.error = shortcutError ?? macLocalized("請先設定可用的恢復快捷鍵。"); return }
        // Avoid starting a new engine while hiding the current set.
        guard !model.library.launching else { model.error = macLocalized("請等遊戲啟動完成後再隱藏。"); return }
        transition = true
        previousApp = NSWorkspace.shared.frontmostApplication
        hiddenApps = model.sessions.entries.compactMap { NSRunningApplication(processIdentifier: $0.process.processIdentifier) }.filter { !$0.isHidden }
        let entries = model.sessions.entries
        let request = "hide:" + UUID().uuidString
        do {
            for entry in entries where entry.process.isRunning {
                guard let directory = entry.visibilityDirectory else { throw CocoaError(.fileNoSuchFile) }
                try request.write(to: directory.appendingPathComponent("request"), atomically: true, encoding: .utf8)
            }
        } catch {
            showGames(); transition = false
            model.error = macLocalized("此遊戲尚未載入新版隱藏控制，請存檔後重新開啟遊戲。")
            return
        }
        Task { @MainActor in
            func acknowledged() -> Bool {
                entries.allSatisfy { entry in
                    !entry.process.isRunning || entry.visibilityDirectory.map { (try? String(contentsOf: $0.appendingPathComponent("ack"), encoding: .utf8)) == request } == true
                }
            }
            for _ in 0..<60 {
                if acknowledged() { break }
                try? await Task.sleep(nanoseconds: 50_000_000)
            }
            guard acknowledged(), model.sessions.pauseAll() else {
                model.sessions.resumeAll(); self.showGames()
                self.hiddenApps = []; self.transition = false
                model.error = macLocalized("遊戲未回覆隱藏確認，已恢復；請稍後重試。")
                return
            }
            self.hidden = true
            NSApp.hide(nil)
            NSApp.setActivationPolicy(.accessory)
            self.transition = false
        }
    }

    private func showGames() {
        for entry in model?.sessions.entries ?? [] where entry.process.isRunning {
            if let directory = entry.visibilityDirectory {
                try? ("show:" + UUID().uuidString).write(to: directory.appendingPathComponent("request"), atomically: true, encoding: .utf8)
            }
        }
    }

    func restore(gameID: String? = nil) {
        guard !transition, let model else { return }
        transition = true
        NSApp.setActivationPolicy(.regular)
        NSApp.unhide(nil)
        NSApp.activate(ignoringOtherApps: true)
        guard model.sessions.resumeAll() else {
            transition = false; model.error = macLocalized("未能解除遊戲暫停，請再次點擊遊戲名稱重試。"); return
        }
        let entries = model.sessions.entries
        let request = "show:" + UUID().uuidString
        do {
            for entry in entries where entry.process.isRunning {
                guard let directory = entry.visibilityDirectory else { throw CocoaError(.fileNoSuchFile) }
                try request.write(to: directory.appendingPathComponent("request"), atomically: true, encoding: .utf8)
            }
        } catch { transition = false; model.error = macLocalized("無法送出恢復指令，請點擊遊戲名稱重試。"); return }
        Task { @MainActor in
            func acknowledged() -> Bool {
                entries.allSatisfy { entry in !entry.process.isRunning || entry.visibilityDirectory.map {
                    (try? String(contentsOf: $0.appendingPathComponent("ack"), encoding: .utf8)) == request
                } == true }
            }
            for _ in 0..<100 {
                if acknowledged() { break }
                try? await Task.sleep(nanoseconds: 50_000_000)
            }
            self.transition = false
            guard acknowledged() else {
                model.error = macLocalized("遊戲尚未回覆恢復確認；程序已解除暫停，可點擊底部遊戲名稱重試或結束遊戲。")
                return
            }
            self.hidden = false
            let target = entries.first(where: { $0.id == gameID }) ?? entries.first(where: { $0.process.processIdentifier == self.previousApp?.processIdentifier }) ?? entries.first
            if let target, let app = NSRunningApplication(processIdentifier: target.process.processIdentifier) {
                app.unhide(); app.activate(options: [.activateIgnoringOtherApps, .activateAllWindows])
            }
            self.hiddenApps = []
        }
    }

}

struct MacPrivacyShortcutSettings: View {
    @ObservedObject private var privacy = MacPrivacyMode.shared
    var body: some View {
        Section(macLocalized("隱藏與暫停快捷鍵")) {
            HStack {
                Text(macLocalized("隱藏／恢復 AliceHub 與所有遊戲"))
                Spacer()
                Button(privacy.recording ? macLocalized("請按組合鍵…") : privacy.shortcutLabel) { privacy.beginRecording() }
                    .accessibilityLabel(macLocalized("錄製隱藏快捷鍵"))
            }
            HStack {
                Text(macLocalized("全域生效；隱藏時暫停遊戲與聲音，再按一次恢復。"))
                    .font(.caption).foregroundStyle(.secondary)
                Spacer()
                if privacy.recording { Button(macLocalized("取消（Esc）")) { privacy.cancelRecording() } }
                Button(macLocalized("恢復預設")) { privacy.resetShortcut() }
            }
            if let error = privacy.shortcutError { Text(error).foregroundStyle(.red).font(.caption) }
        }
        .onDisappear { privacy.cancelRecording() }
    }
}
