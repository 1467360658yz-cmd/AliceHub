import Foundation
import Combine
import Darwin

@MainActor final class MacGameSessions: ObservableObject {
    struct Entry: Identifiable {
        let id: String
        let name: String
        let savePath: String
        let syncKey: String?
        let process: Process
        let output: FileHandle?
        let visibilityDirectory: URL?
    }
    @Published private(set) var entries: [Entry] = []
    // Use one signalling mechanism for both directions; never mix with Process.suspend().
    private func signal(_ process: Process, _ signal: Int32) -> Bool {
        guard process.isRunning else { return true }
        let pid = process.processIdentifier
        guard pid > 0 else { return false }
        return kill(pid, signal) == 0 || errno == ESRCH
    }
    func pauseAll() -> Bool {
        for entry in entries {
            guard signal(entry.process, SIGSTOP) else { resumeAll(); return false }
        }
        return true
    }
    @discardableResult func resumeAll() -> Bool {
        var success = true
        for entry in entries { if !signal(entry.process, SIGCONT) { success = false } }
        return success
    }
    enum SessionError: LocalizedError {
        case alreadyRunning
        var errorDescription: String? { "此遊戲或共用同一存檔的遊戲已在執行中。" }
    }
    func start(id: String, name: String, savePath: String, syncKey: String? = nil, process: Process, output: FileHandle?, visibilityDirectory: URL? = nil, onExit: @escaping (Process) -> Void) throws {
        guard !entries.contains(where: { $0.id == id || $0.savePath == savePath || (syncKey != nil && $0.syncKey == syncKey) }) else { try? output?.close(); throw SessionError.alreadyRunning }
        process.terminationHandler = { [weak self] child in
            DispatchQueue.main.async {
                guard let self, let i = self.entries.firstIndex(where: { $0.process === child }) else { return }
                let entry = self.entries.remove(at: i)
                try? entry.output?.close()
                if let directory = entry.visibilityDirectory { try? FileManager.default.removeItem(at: directory) }
                onExit(child)
            }
        }
        do { try process.run() }
        catch { try? output?.close(); throw error }
        entries.append(Entry(id: id, name: name, savePath: savePath, syncKey: syncKey, process: process, output: output, visibilityDirectory: visibilityDirectory))
    }
    func stop(_ id: String) {
        guard let entry = entries.first(where: { $0.id == id }), entry.process.isRunning else { return }
        _ = signal(entry.process, SIGCONT)
        if let directory = entry.visibilityDirectory {
            try? ("show:" + UUID().uuidString).write(to: directory.appendingPathComponent("request"), atomically: true, encoding: .utf8)
        }
        entry.process.terminate()
    }
    func stopAll() { for entry in entries { stop(entry.id) } }
}
