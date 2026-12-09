import Foundation
import Combine

// All state transitions run on the main thread. Workers retain their existing atomic installers.
@MainActor final class DownloadQueue: ObservableObject {
    enum State: String, Codable { case waiting, running, stopping, paused, completed, failed, cancelled }
    struct Snapshot {
        var running: Bool
        var succeeded: Bool = false
        var failure: String? = nil
        var detail: String = ""
        var fraction: Double? = nil
        var completedBytes: Int64? = nil
        var totalBytes: Int64? = nil
    }
    struct Record: Codable, Identifiable {
        var id = UUID()
        var key: String
        let title: String
        var state: State = .waiting
        var detail = ""
        var fraction: Double?
        var completedBytes: Int64?
        var totalBytes: Int64?
        var progressLabel: String? {
            let percentage = fraction.map { "\(Int(min(1, max(0, $0)) * 100))%" }
            guard let done = completedBytes, let total = totalBytes, total > 0 else { return percentage }
            let unit: Double = total >= 1_073_741_824 ? 1_073_741_824 : 1_048_576
            let suffix = total >= 1_073_741_824 ? "GB" : "MB"
            let sizes = String(format: "%.2f %@ / %.2f %@", Double(max(0, min(done, total))) / unit, suffix, Double(total) / unit, suffix)
            return [percentage, sizes].compactMap { $0 }.joined(separator: " · ")
        }
        var payload: Data?
    }
    final class Worker {
        let start: () -> Void
        let cancel: () -> Void
        let snapshot: () -> Snapshot
        init(start: @escaping () -> Void, cancel: @escaping () -> Void, snapshot: @escaping () -> Snapshot) {
            self.start = start; self.cancel = cancel; self.snapshot = snapshot
        }
    }
    @Published private(set) var records: [Record] = []
    @Published var storageError: String?
    var canStart: () -> Bool = { true }
    var didFinish: () -> Void = {}
    var activeChanged: (Bool) -> Void = { _ in }
    private var workers: [UUID: Worker] = [:]
    private var stopTargets: [UUID: State] = [:]
    private var active: UUID?
    private var timer: Timer?
    private var activity: NSObjectProtocol?
    private let store: URL?
    init(store: URL? = nil) { self.store = store }
    deinit { timer?.invalidate(); if let activity { ProcessInfo.processInfo.endActivity(activity) } }
    var unfinished: Int { records.filter { [.waiting, .running, .stopping, .paused].contains($0.state) }.count }
    func contains(_ key: String) -> Bool { records.contains { $0.key == key && [.waiting, .running, .stopping, .paused].contains($0.state) } }
    @discardableResult func enqueue(key: String, title: String, payload: Data? = nil, worker: Worker) -> UUID {
        if let existing = records.first(where: { $0.key == key && [.waiting, .running, .stopping, .paused].contains($0.state) }) { return existing.id }
        let record = Record(key: key, title: title, payload: payload)
        workers[record.id] = worker; records.append(record); save(); beginTimer(); tick()
        return record.id
    }
    func restore(normalizeKey: (String) -> String = { $0 }, makeWorker: (Data) -> Worker?) {
        guard records.isEmpty, let store, FileManager.default.fileExists(atPath: store.path) else { return }
        do {
            records = try JSONDecoder().decode([Record].self, from: Data(contentsOf: store))
            for i in records.indices {
                records[i].key = normalizeKey(records[i].key)
                if let data = records[i].payload { workers[records[i].id] = makeWorker(data) }
                if [.waiting, .running, .stopping].contains(records[i].state) { records[i].state = .paused }
                if records[i].state != .completed && workers[records[i].id] == nil {
                    records[i].state = .failed; records[i].detail = macLocalized("此任務無法恢復，請從遊戲頁面重新加入。")
                }
            }
        } catch { storageError = error.localizedDescription }
    }
    func pause(_ id: UUID) { stop(id, target: .paused) }
    func cancel(_ id: UUID) { stop(id, target: .cancelled) }
    private func stop(_ id: UUID, target: State) {
        guard let i = records.firstIndex(where: { $0.id == id }) else { return }
        if active == id {
            stopTargets[id] = target; records[i].state = .stopping; workers[id]?.cancel()
        } else if records[i].state != .completed { records[i].state = target }
        save()
    }
    func resume(_ id: UUID) {
        guard let i = records.firstIndex(where: { $0.id == id }), [.paused, .failed, .cancelled].contains(records[i].state), workers[id] != nil,
              !records.contains(where: { $0.id != id && $0.key == records[i].key && [.waiting, .running, .stopping, .paused].contains($0.state) }) else { return }
        let rejoin = records[i].state == .cancelled || records[i].state == .failed
        records[i].state = .waiting; records[i].detail = ""
        if rejoin { let record = records.remove(at: i); records.append(record) }
        save(); beginTimer(); tick()
    }
    func prioritize(_ id: UUID) {
        guard let i = records.firstIndex(where: { $0.id == id && $0.state == .waiting }) else { return }
        let record = records.remove(at: i)
        let position = records.firstIndex(where: { $0.state == .waiting }) ?? records.endIndex
        records.insert(record, at: position); save()
    }
    func clearFinished() {
        let removed = records.filter { [.completed, .failed, .cancelled].contains($0.state) }.map(\.id)
        records.removeAll { removed.contains($0.id) }; removed.forEach { workers[$0] = nil }; save()
    }
    private func beginTimer() {
        if timer == nil { timer = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in Task { @MainActor in self?.tick() } } }
    }
    func tick() {
        if let id = active, let i = records.firstIndex(where: { $0.id == id }), let worker = workers[id] {
            let value = worker.snapshot()
            records[i].detail = value.detail; records[i].fraction = value.fraction
            records[i].completedBytes = value.completedBytes; records[i].totalBytes = value.totalBytes
            if !value.running {
                records[i].state = value.succeeded ? .completed : stopTargets[id] ?? .failed
                if records[i].state == .completed { records[i].detail = ""; records[i].fraction = 1; records[i].completedBytes = records[i].totalBytes }
                if records[i].state == .failed { records[i].detail = value.failure ?? macLocalized("任務未完成，請重試。") }
                stopTargets[id] = nil; active = nil; activeChanged(false)
                if let activity { ProcessInfo.processInfo.endActivity(activity); self.activity = nil }
                save(); didFinish()
            }
        }
        if active == nil, canStart(), let i = records.firstIndex(where: { $0.state == .waiting }), let worker = workers[records[i].id] {
            active = records[i].id; records[i].state = .running; records[i].detail = ""; records[i].fraction = nil
            activity = ProcessInfo.processInfo.beginActivity(options: [.userInitiated, .idleSystemSleepDisabled], reason: "AliceHub download queue")
            save(); activeChanged(true); worker.start()
        }
        if active == nil && !records.contains(where: { $0.state == .waiting }) { timer?.invalidate(); timer = nil }
    }
    private func save() {
        guard let store else { return }
        do {
            try FileManager.default.createDirectory(at: store.deletingLastPathComponent(), withIntermediateDirectories: true)
            try JSONEncoder().encode(records).write(to: store, options: .atomic)
            storageError = nil
        } catch { storageError = error.localizedDescription }
    }
}
