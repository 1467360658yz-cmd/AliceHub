import Foundation
import Combine
import Darwin

@MainActor final class MacGameSessions: ObservableObject {
    struct Entry: Identifiable {
        let id: String
        let name: String
        let savePath: String
        let syncSaveKey: String?
        let process: Process
        let output: FileHandle?
        let visibilityDirectory: URL?
    }
    @Published private(set) var entries: [Entry] = []
    private var paused: [Process] = []
    private var stopping: Set<ObjectIdentifier> = []
    var quitRequestHandler: ((URL) -> Void)?
    private var terminateWorkItems: [ObjectIdentifier: DispatchWorkItem] = [:]
    private var killWorkItems: [ObjectIdentifier: DispatchWorkItem] = [:]

    private func cancelStopWorkItems(for process: Process) {
        let key = ObjectIdentifier(process)
        terminateWorkItems.removeValue(forKey: key)?.cancel()
        killWorkItems.removeValue(forKey: key)?.cancel()
    }

    private static func writeQuitRequestAsync(directory: URL) {
        DispatchQueue.global(qos: .userInitiated).async {
            let body: [String: Any] = [
                "id": UUID().uuidString,
                "op": "quit",
                "expires": Date().timeIntervalSince1970 + 1.0,
            ]
            guard let data = try? JSONSerialization.data(withJSONObject: body) else { return }
            try? data.write(to: directory.appendingPathComponent("modifier-request.json"), options: .atomic)
        }
    }

    func consumeIntentionalStop(_ process: Process) -> Bool {
        stopping.remove(ObjectIdentifier(process)) != nil
    }
    func pauseAll() -> Bool {
        for entry in entries where entry.process.isRunning && !paused.contains(where: { $0 === entry.process }) {
            let pid = entry.process.processIdentifier
            guard pid > 0 else { continue }
            if kill(pid, SIGSTOP) != 0 && errno != ESRCH {
                resumeAll()
                return false
            }
            paused.append(entry.process)
        }
        return true
    }
    @discardableResult func resumeAll() -> Bool {
        var success = true
        // Recover even if the in-memory paused list was cleared by an earlier attempt.
        for entry in entries where entry.process.isRunning {
            let pid = entry.process.processIdentifier
            guard pid > 0 else { continue }
            if kill(pid, SIGCONT) != 0 && errno != ESRCH { success = false }
        }
        if success { paused.removeAll() }
        return success
    }
    enum SessionError: LocalizedError {
        case alreadyRunning
        var errorDescription: String? { macLocalized("此遊戲或共用同一存檔的遊戲已在執行中。") }
    }
    func start(id: String, name: String, savePath: String, syncSaveKey: String? = nil, process: Process, output: FileHandle?, visibilityDirectory: URL? = nil, onExit: @escaping (Process) -> Void) throws {
        let conflict = entries.contains { entry in
            entry.id == id ||
            entry.savePath == savePath ||
            (syncSaveKey != nil && entry.syncSaveKey == syncSaveKey)
        }
        guard !conflict else { try? output?.close(); throw SessionError.alreadyRunning }
        process.terminationHandler = { [weak self] child in
            DispatchQueue.main.async {
                guard let self else { return }
                self.cancelStopWorkItems(for: child)
                guard let i = self.entries.firstIndex(where: { $0.process === child }) else { return }
                let entry = self.entries.remove(at: i)
                self.paused.removeAll { $0 === child }
                try? entry.output?.close()
                if let directory = entry.visibilityDirectory { try? FileManager.default.removeItem(at: directory) }
                onExit(child)
                self.stopping.remove(ObjectIdentifier(child))
            }
        }
        do { try process.run() }
        catch { try? output?.close(); throw error }
        entries.append(Entry(id: id, name: name, savePath: savePath, syncSaveKey: syncSaveKey, process: process, output: output, visibilityDirectory: visibilityDirectory))
    }
    func stop(_ id: String) {
        guard let entry = entries.first(where: { $0.id == id }), entry.process.isRunning else { return }
        let process = entry.process
        let key = ObjectIdentifier(process)
        stopping.insert(key)
        cancelStopWorkItems(for: process)
        let initialPid = process.processIdentifier
        if initialPid > 0 { _ = kill(initialPid, SIGCONT) }
        paused.removeAll { $0 === process }
        let visibilityDirectory = entry.visibilityDirectory

        let fallbackTerminate: () -> Void = { [weak self, weak process, visibilityDirectory] in
            guard let self, let process,
                  self.entries.contains(where: { $0.process === process }),
                  process.isRunning else { return }
            let expectedPid = process.processIdentifier
            if expectedPid > 0 { _ = kill(expectedPid, SIGCONT) }
            if let directory = visibilityDirectory {
                try? ("show:" + UUID().uuidString).write(to: directory.appendingPathComponent("request"), atomically: true, encoding: .utf8)
            }
            process.terminate()
            guard expectedPid > 0 else { return }
            let killWork = DispatchWorkItem { [weak self, weak process] in
                guard let self, let process,
                      self.entries.contains(where: { $0.process === process }),
                      process.isRunning else { return }
                let pid = process.processIdentifier
                guard pid == expectedPid, pid > 0 else { return }
                self.killWorkItems.removeValue(forKey: ObjectIdentifier(process))
                _ = kill(pid, SIGCONT)
                _ = kill(pid, SIGKILL)
            }
            self.killWorkItems[ObjectIdentifier(process)] = killWork
            DispatchQueue.main.asyncAfter(deadline: .now() + 2.5) {
                guard !killWork.isCancelled else { return }
                killWork.perform()
            }
        }

        if let directory = visibilityDirectory {
            if let handler = quitRequestHandler {
                handler(directory)
            } else {
                Self.writeQuitRequestAsync(directory: directory)
            }
            let termWork = DispatchWorkItem { [weak self, weak process] in
                guard let self, let process else { return }
                self.terminateWorkItems.removeValue(forKey: ObjectIdentifier(process))
                fallbackTerminate()
            }
            terminateWorkItems[key] = termWork
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.6) {
                guard !termWork.isCancelled else { return }
                termWork.perform()
            }
        } else {
            fallbackTerminate()
        }
    }
    func stopAll() { for entry in entries { stop(entry.id) } }
    func forceStopAll() {
        for entry in entries where entry.process.isRunning {
            cancelStopWorkItems(for: entry.process)
            stopping.insert(ObjectIdentifier(entry.process))
            let pid = entry.process.processIdentifier
            if pid > 0 {
                _ = kill(pid, SIGCONT)
                _ = kill(pid, SIGKILL)
            }
            paused.removeAll { $0 === entry.process }
        }
    }
}
