import AppKit

// Fixture type supplies the file/cover identity used by the runtime-bundle builder.
struct Game { let url: URL; let artworkKey: String? = nil }
@main struct SessionChecks {
    @MainActor static func main() async throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: root) }
        let sessions = MacGameSessions()
        defer { sessions.stopAll() }
        var ended: [String] = []
        func process(_ path: String = "/bin/sleep") -> Process { let p = Process(); p.executableURL = URL(fileURLWithPath: path); p.arguments = ["10"]; return p }
        let a = process(), b = process()
        try sessions.start(id: "a", name: "遊戲甲", savePath: "saves/a", process: a, output: nil) { _ in ended.append("a") }
        try sessions.start(id: "b", name: "遊戲乙", savePath: "saves/b", process: b, output: nil) { _ in ended.append("b") }
        precondition(sessions.entries.count == 2 && a.isRunning && b.isRunning)
        do { try sessions.start(id: "a", name: "duplicate", savePath: "saves/c", process: process(), output: nil) { _ in }; preconditionFailure("duplicate accepted") } catch MacGameSessions.SessionError.alreadyRunning {}
        do { try sessions.start(id: "c", name: "shared save", savePath: "saves/b", process: process(), output: nil) { _ in }; preconditionFailure("shared saves accepted") } catch MacGameSessions.SessionError.alreadyRunning {}
        sessions.stop("a")
        for _ in 0..<100 where ended.isEmpty { try await Task.sleep(nanoseconds: 20_000_000) }
        precondition(ended == ["a"] && sessions.entries.map(\.id) == ["b"] && b.isRunning)
        do { try sessions.start(id: "bad", name: "bad", savePath: "bad", process: process("/missing-engine"), output: nil) { _ in }; preconditionFailure("missing engine accepted") } catch {}
        precondition(sessions.entries.count == 1)
        sessions.stopAll()
        for _ in 0..<100 where !sessions.entries.isEmpty { try await Task.sleep(nanoseconds: 20_000_000) }
        precondition(sessions.entries.isEmpty && ended.count == 2)
        func waitForBytes(_ url: URL, greaterThan minCount: Int, timeoutMs: Int = 5000) async throws -> Int {
            let steps = max(1, timeoutMs / 20)
            for _ in 0..<steps {
                if let data = try? Data(contentsOf: url), data.count > minCount {
                    return data.count
                }
                try await Task.sleep(nanoseconds: 20_000_000)
            }
            return (try? Data(contentsOf: url).count) ?? 0
        }
        let heartbeat = root.appendingPathComponent("heartbeat")
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        let ticker = Process(); ticker.executableURL = URL(fileURLWithPath: "/usr/bin/perl")
        ticker.arguments = ["-e", "open(F, '>>', $ARGV[0]) or die; select(F); $|=1; while(1){print F 'x'; select(undef,undef,undef,0.02)}", heartbeat.path]
        try sessions.start(id: "ticker", name: "ticker", savePath: "ticker", process: ticker, output: nil) { _ in }
        let started = try await waitForBytes(heartbeat, greaterThan: 0)
        precondition(started > 0, "ticker failed to emit heartbeat")
        precondition(sessions.pauseAll())
        try await Task.sleep(nanoseconds: 100_000_000)
        let frozen = try Data(contentsOf: heartbeat).count
        precondition(frozen > 0)
        try await Task.sleep(nanoseconds: 200_000_000)
        let stillFrozen = try Data(contentsOf: heartbeat).count
        precondition(stillFrozen == frozen)
        sessions.resumeAll()
        let resumed = try await waitForBytes(heartbeat, greaterThan: frozen, timeoutMs: 2000)
        precondition(resumed > frozen)
        // Second pause/resume cycle must genuinely pause again (regression test for Process.suspend count desync).
        precondition(sessions.pauseAll())
        try await Task.sleep(nanoseconds: 100_000_000)
        let frozen2 = try Data(contentsOf: heartbeat).count
        try await Task.sleep(nanoseconds: 200_000_000)
        let stillFrozen2 = try Data(contentsOf: heartbeat).count
        precondition(stillFrozen2 == frozen2, "second pauseAll cycle failed to stop process")
        precondition(sessions.resumeAll())
        let resumed2 = try await waitForBytes(heartbeat, greaterThan: frozen2, timeoutMs: 2000)
        precondition(resumed2 > frozen2, "second resumeAll cycle failed to resume process")
        precondition(sessions.pauseAll())
        sessions.stopAll()
        for _ in 0..<100 where !sessions.entries.isEmpty { try await Task.sleep(nanoseconds: 20_000_000) }
        precondition(sessions.entries.isEmpty, "stopped suspended game must terminate")
        // A child ignoring SIGTERM must be terminated cleanly by forceStopAll (quit escalation).
        let stubbornReady = root.appendingPathComponent("stubborn-ready")
        let stubborn = Process()
        stubborn.executableURL = URL(fileURLWithPath: "/usr/bin/perl")
        stubborn.arguments = ["-e", "$SIG{TERM}='IGNORE'; open(F, '>', $ARGV[0]) or die; print F '1'; close(F); while(1){ select(undef,undef,undef,0.1) }", stubbornReady.path]
        var stubbornEnded = false
        try sessions.start(id: "stubborn", name: "stubborn", savePath: "stubborn", process: stubborn, output: nil) { _ in stubbornEnded = true }
        let stubbornStarted = try await waitForBytes(stubbornReady, greaterThan: 0)
        precondition(stubbornStarted > 0, "stubborn child did not become ready")
        sessions.stopAll()
        try await Task.sleep(nanoseconds: 150_000_000)
        sessions.forceStopAll()
        for _ in 0..<100 where !sessions.entries.isEmpty { try await Task.sleep(nanoseconds: 20_000_000) }
        precondition(sessions.entries.isEmpty && stubbornEnded, "forceStopAll must terminate SIGTERM-ignoring child")
        let first = try MacGameBundle.prepare(engine: URL(fileURLWithPath: "/bin/sleep"), game: Game(url: root.appendingPathComponent("A")), title: "遊戲甲", root: root, resources: root)
        let second = try MacGameBundle.prepare(engine: URL(fileURLWithPath: "/bin/sleep"), game: Game(url: root.appendingPathComponent("B")), title: "遊戲乙", root: root, resources: root)
        // Untrusted titles (".", "..", "", >251 bytes) must never escape Contents/MacOS or fail.
        for badTitle in [".", "..", "", String(repeating: "長", count: 120)] {
            let safeExe = try MacGameBundle.prepare(engine: URL(fileURLWithPath: "/bin/sleep"), game: Game(url: root.appendingPathComponent("Bad")), title: badTitle, root: root, resources: root)
            precondition(safeExe.lastPathComponent == "Game" && FileManager.default.fileExists(atPath: safeExe.path))
        }
        let bundleA = Bundle(url: first.deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent())!
        let bundleB = Bundle(url: second.deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent())!
        precondition(bundleA.bundleIdentifier != bundleB.bundleIdentifier)
        precondition(bundleA.object(forInfoDictionaryKey: "CFBundleDisplayName") as? String == "遊戲甲")
        precondition(bundleB.object(forInfoDictionaryKey: "CFBundleDisplayName") as? String == "遊戲乙")
        precondition(NSImage(contentsOf: bundleA.resourceURL!.appendingPathComponent("Game.icns")) != nil)
        precondition(bundleA.object(forInfoDictionaryKey: "LSUIElement") as? Bool == true)
        let iconA = try Data(contentsOf: bundleA.resourceURL!.appendingPathComponent("Game.icns"))
        let iconB = try Data(contentsOf: bundleB.resourceURL!.appendingPathComponent("Game.icns"))
        precondition(iconA != iconB, "fallback icons must be distinct")
        print("PASS: two concurrent processes, independent stop/exit cleanup, duplicate/save collision protection, launch failure cleanup, unique per-game bundle names/IDs and valid icons")
    }
}
