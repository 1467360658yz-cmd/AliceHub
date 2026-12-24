// Appended to the generated store by test_adapters.py so its private state
// can be exercised without adding test hooks to the application.
private extension GameArtworkStore {
    static func waiterCount(_ key: String) -> Int {
        stateLock.lock()
        defer { stateLock.unlock() }
        return inFlight[key]?.waiters.count ?? 0
    }

    static func verifyScheduling() async {
        precondition(decodeQueue.maxConcurrentOperationCount == 2)
        decodeQueue.isSuspended = true
        let offscreen = Task {
            await sharedLoad(dedupKey: "gone") { _ in fatalError("cancelled decode started") }
        }
        let first = Task {
            await sharedLoad(dedupKey: "same") { _ in NSImage(size: NSSize(width: 8, height: 8)) }
        }
        let second = Task {
            await sharedLoad(dedupKey: "same") { _ in NSImage(size: NSSize(width: 8, height: 8)) }
        }
        while waiterCount("gone") != 1 || waiterCount("same") != 2 { await Task.yield() }
        offscreen.cancel()
        first.cancel()
        let cancelled = await offscreen.value
        let detached = await first.value
        precondition(cancelled == nil && detached == nil)
        precondition(waiterCount("gone") == 0 && waiterCount("same") == 1)

        decodeQueue.isSuspended = false
        // Verify the surviving shared waiter independently of the purge.
        let survivor = await second.value
        precondition(survivor != nil)
        decodeQueue.isSuspended = true
        let old = Task {
            await sharedLoad(dedupKey: "purge") { _ in fatalError("purged decode started") }
        }
        while waiterCount("purge") != 1 { await Task.yield() }
        clearCache()
        let purged = await old.value
        precondition(purged == nil)
        let fresh = Task {
            await sharedLoad(dedupKey: "purge") { _ in NSImage(size: NSSize(width: 9, height: 9)) }
        }
        while waiterCount("purge") != 1 { await Task.yield() }
        decodeQueue.isSuspended = false
        let replacement = await fresh.value
        precondition(replacement != nil)
    }
}

@main
struct ArtworkChecks {
    static func main() async {
        await GameArtworkStore.verifyScheduling()
    }
}
