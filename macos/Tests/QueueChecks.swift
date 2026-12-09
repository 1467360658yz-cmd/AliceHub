import Foundation

@main @MainActor struct QueueChecks {
    final class Fake {
        var value = DownloadQueue.Snapshot(running: false)
        var starts = 0
        var cancelled = false
        var worker: DownloadQueue.Worker {
            .init(start: { self.starts += 1; self.value = .init(running: true) }, cancel: { self.cancelled = true }, snapshot: { self.value })
        }
        func finish(_ success: Bool) { value = .init(running: false, succeeded: success, failure: success ? nil : "network error") }
    }
    static func main() throws {
        var displayed = DownloadQueue.Record(key: "size", title: "Size")
        displayed.fraction = 0.14; displayed.completedBytes = Int64(0.29 * 1_073_741_824); displayed.totalBytes = Int64(2.13 * 1_073_741_824)
        precondition(displayed.progressLabel == "14% · 0.29 GB / 2.13 GB")
        displayed.fraction = 0.5; displayed.completedBytes = 524_288; displayed.totalBytes = 1_048_576
        precondition(displayed.progressLabel == "50% · 0.50 MB / 1.00 MB")
        displayed.totalBytes = 0; precondition(displayed.progressLabel == "50%")
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: root) }
        let queue = DownloadQueue(store: root.appendingPathComponent("queue.json"))
        let a = Fake(), b = Fake(), c = Fake()
        let first = queue.enqueue(key: "a", title: "Game", payload: Data([1]), worker: a.worker)
        let second = queue.enqueue(key: "b", title: "MOD", payload: Data([2]), worker: b.worker)
        let third = queue.enqueue(key: "c", title: "Patch", payload: Data([3]), worker: c.worker)
        precondition(a.starts == 1 && b.starts == 0 && c.starts == 0, "serial scheduling")
        precondition(queue.enqueue(key: "a", title: "Duplicate", worker: Fake().worker) == first && queue.records.count == 3, "duplicate suppression")
        queue.prioritize(third)
        queue.pause(first)
        precondition(a.cancelled && queue.records.first(where: { $0.id == first })?.state == .stopping)
        queue.tick(); precondition(c.starts == 0, "wait for cancellation to finish")
        a.finish(false); queue.tick()
        precondition(c.starts == 1 && b.starts == 0, "prioritized task starts after stop")
        queue.cancel(second); queue.tick(); precondition(b.starts == 0, "cancel pending without starting")
        c.finish(false); queue.tick()
        precondition(queue.records.first(where: { $0.id == third })?.state == .failed)
        queue.resume(third); precondition(c.starts == 2, "failed retry")
        c.finish(true); queue.tick()
        queue.resume(first); precondition(a.starts == 2, "pause resume")
        a.value = .init(running: true, detail: "50 / 100", fraction: 0.5); queue.tick()
        precondition(queue.records.first(where: { $0.id == first })?.fraction == 0.5)
        // Persisted active work is restored paused, never silently starts network traffic.
        let restored = DownloadQueue(store: root.appendingPathComponent("queue.json"))
        let recovery = Fake()
        restored.restore(normalizeKey: { "normalized:" + $0 }) { _ in recovery.worker }
        precondition(restored.records.allSatisfy { $0.key.hasPrefix("normalized:") })
        precondition(restored.records.first(where: { $0.id == first })?.state == .paused && recovery.starts == 0)
        restored.resume(first); precondition(recovery.starts == 1)
        recovery.finish(true); restored.tick(); restored.clearFinished()
        precondition(restored.records.isEmpty)
        // Cancellation arriving during atomic final commit must not hide successful installation.
        queue.cancel(first); a.finish(true); queue.tick()
        precondition(queue.records.first(where: { $0.id == first })?.state == .completed)
        let gated = DownloadQueue(); var allowed = false; gated.canStart = { allowed }
        let d = Fake(); _ = gated.enqueue(key: "d", title: "Gated", worker: d.worker)
        precondition(d.starts == 0); allowed = true; gated.tick(); precondition(d.starts == 1)
        d.finish(true); gated.tick()
        let order = DownloadQueue(); var ready = false; order.canStart = { ready }
        let e = Fake(), f = Fake()
        let eID = order.enqueue(key: "e", title: "Cancelled then re-added", worker: e.worker)
        _ = order.enqueue(key: "f", title: "Already waiting", worker: f.worker)
        order.cancel(eID); order.resume(eID); ready = true; order.tick()
        precondition(f.starts == 1 && e.starts == 0, "cancelled task rejoins at queue tail")
        f.finish(true); order.tick(); precondition(e.starts == 1)
        e.finish(true); order.tick()
        let failedQueue = DownloadQueue(); let failedWorker = Fake()
        _ = failedQueue.enqueue(key: "failed", title: "Failure", worker: failedWorker.worker)
        failedWorker.finish(false); failedQueue.tick(); failedQueue.clearFinished()
        precondition(failedQueue.records.isEmpty, "failed history can be cleared")
        print("PASS: serial queue, deduplication, reorder, pending cancellation, stop barrier, pause/resume, failure retry, progress, durable restore, commit race, external-operation gate")
    }
}
