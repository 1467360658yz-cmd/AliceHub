import Foundation
import Combine
import Darwin

@MainActor final class MacGameSessions: ObservableObject {
    struct Entry: Identifiable {
        let id: String
        let name: String
        let savePath: String
        let process: Process
        let output: FileHandle?
        let visibilityDirectory: URL?
    }
    @Published private(set) var entries: [Entry] = []
    private var paused: [Process] = []
    func pauseAll() -> Bool {
        for entry in entries where entry.process.isRunning && !paused.contains(where: { $0 === entry.process }) {
            guard entry.process.suspend() else { resumeAll(); return false }
            paused.append(entry.process)
        }
        return true
    }
    @discardableResult func resumeAll() -> Bool {
        var success = true
        // Recover even if the in-memory paused list was cleared by an earlier attempt.
        for entry in entries where entry.process.isRunning {
            if kill(entry.process.processIdentifier, SIGCONT) != 0 { success = false }
        }
        if success { paused.removeAll() }
        return success
    }
    enum SessionError: LocalizedError {
        case alreadyRunning
        var errorDescription: String? { "此遊戲或共用同一存檔的遊戲已在執行中。" }
    }
    func start(id: String, name: String, savePath: String, process: Process, output: FileHandle?, visibilityDirectory: URL? = nil, onExit: @escaping (Process) -> Void) throws {
        guard !entries.contains(where: { $0.id == id || $0.savePath == savePath }) else { try? output?.close(); throw SessionError.alreadyRunning }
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
        entries.append(Entry(id: id, name: name, savePath: savePath, process: process, output: output, visibilityDirectory: visibilityDirectory))
    }
    func stop(_ id: String) {
        guard let entry = entries.first(where: { $0.id == id }), entry.process.isRunning else { return }
        _ = kill(entry.process.processIdentifier, SIGCONT)
        paused.removeAll { $0 === entry.process }
        if let directory = entry.visibilityDirectory {
            try? ("show:" + UUID().uuidString).write(to: directory.appendingPathComponent("request"), atomically: true, encoding: .utf8)
        }
        entry.process.terminate()
    }
    func stopAll() { for entry in entries { stop(entry.id) } }
}
