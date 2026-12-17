import Foundation

/// One presented panel at a time; its immutable endpoint belongs to a single launch UUID.
final class MacModifierClient: @unchecked Sendable {
    private static let selectionLock = NSLock()
    private static var selected: MacModifierClient?
    static var current: MacModifierClient? {
        get { selectionLock.lock(); defer { selectionLock.unlock() }; return selected }
        set { selectionLock.lock(); defer { selectionLock.unlock() }; selected = newValue }
    }
    static let failure = Notification.Name("AliceHub.ModifierFailure")
    static let ioQueue = DispatchQueue(label: "AliceHub.Modifier.IO", qos: .userInitiated)
    static var reloadGamepadHandler: ((String?) -> Void)?
    static var reloadUpscalerHandler: ((String, [String: Any]) -> Void)?
    static var closeGameHandler: ((MacModifierClient) -> Void)?
    private static let coalesceLock = NSLock()
    private static var coalescedPending: [String: (client: MacModifierClient, op: String, args: [String: Any])] = [:]
    private static var coalescedScheduled: Set<String> = []
    let directory: URL
    let engine: String
    let gameID: String
    let initialStateJSON: String
    private let lock = NSLock()

    init(directory: URL) throws {
        self.directory = directory
        engine = ""; gameID = ""; initialStateJSON = "{}"
    }
    private init(directory: URL, engine: String, gameID: String, initialStateJSON: String) {
        self.directory = directory; self.engine = engine; self.gameID = gameID; self.initialStateJSON = initialStateJSON
    }
    static func connect(directory: URL) throws -> MacModifierClient {
        let probe = try MacModifierClient(directory: directory)
        let state = try probe.request("state")
        guard let engine = state["engine"] as? String else { throw CocoaError(.coderReadCorrupt) }
        return MacModifierClient(
            directory: directory,
            engine: engine,
            gameID: state["game"] as? String ?? "",
            initialStateJSON: state["state"] as? String ?? "{}"
        )
    }
    static func postFailure(_ client: MacModifierClient? = nil) {
        DispatchQueue.main.async { NotificationCenter.default.post(name: failure, object: client) }
    }
    func request(_ op: String, _ arguments: [String: Any] = [:], timeout: TimeInterval = 1.2) throws -> [String: Any] {
        lock.lock(); defer { lock.unlock() }
        let id = UUID().uuidString
        var body = arguments
        body["id"] = id; body["op"] = op; body["expires"] = Date().timeIntervalSince1970 + max(1.0, timeout)
        try JSONSerialization.data(withJSONObject: body).write(to: directory.appendingPathComponent("modifier-request.json"), options: .atomic)
        let end = ProcessInfo.processInfo.systemUptime + timeout
        while ProcessInfo.processInfo.systemUptime < end {
            if let data = try? Data(contentsOf: directory.appendingPathComponent("modifier-response.json")),
               let reply = try? JSONSerialization.jsonObject(with: data) as? [String: Any], reply["id"] as? String == id {
                if reply["error"] != nil { throw CocoaError(.fileReadUnknown) }
                return reply
            }
            Thread.sleep(forTimeInterval: 0.01)
        }
        throw CocoaError(.fileReadUnknown)
    }
    func state() -> String? { try? request("state")["state"] as? String }
    static func state() -> String? { current?.state() }
    static func readNumber(_ op: String, _ args: [String: Any] = [:]) -> Int32? {
        guard let client = current else { postFailure(); return nil }
        do {
            guard let value = try client.request(op, args)["value"] as? NSNumber else {
                throw CocoaError(.coderReadCorrupt)
            }
            return value.int32Value
        } catch {
            postFailure(client)
            return nil
        }
    }
    static func readNumberAsync(_ op: String, _ args: [String: Any] = [:]) async -> Int32? {
        guard let client = current else { postFailure(); return nil }
        return await withCheckedContinuation { (continuation: CheckedContinuation<Int32?, Never>) in
            ioQueue.async {
                do {
                    guard let value = try client.request(op, args)["value"] as? NSNumber else {
                        throw CocoaError(.coderReadCorrupt)
                    }
                    continuation.resume(returning: value.int32Value)
                } catch {
                    postFailure(client)
                    continuation.resume(returning: nil)
                }
            }
        }
    }
    static func number(_ op: String, _ args: [String: Any] = [:]) -> Int32 {
        readNumber(op, args) ?? 0
    }
    static func readJSON(_ op: String, _ args: [String: Any] = [:], timeout: TimeInterval = 1.2) -> String? {
        guard let client = current else { postFailure(); return nil }
        do {
            guard let json = try client.request(op, args, timeout: timeout)["json"] as? String else {
                throw CocoaError(.coderReadCorrupt)
            }
            return json
        } catch {
            postFailure(client)
            return nil
        }
    }
    static func readJSONAsync(_ op: String, _ args: [String: Any] = [:], timeout: TimeInterval = 1.2) async -> String? {
        guard let client = current else { postFailure(); return nil }
        return await withCheckedContinuation { (continuation: CheckedContinuation<String?, Never>) in
            ioQueue.async {
                do {
                    guard let json = try client.request(op, args, timeout: timeout)["json"] as? String else {
                        throw CocoaError(.coderReadCorrupt)
                    }
                    continuation.resume(returning: json)
                } catch {
                    postFailure(client)
                    continuation.resume(returning: nil)
                }
            }
        }
    }
    static func setAudioMixer(master: Int, bgm: Int, se: Int, voice: Int, muteMask: UInt32) {
        sendCoalesced(key: "audioMixer", op: "setAudioMixer", [
            "master": master,
            "bgm": bgm,
            "se": se,
            "voice": voice,
            "muteMask": Int(muteMask & 0x0F),
        ])
    }
    static func quickSaveOp(_ op: String, slot: Int, timeout: TimeInterval = 12.0) async -> String? {
        await readJSONAsync(op, ["slot": slot], timeout: timeout)
    }
    static func send(_ op: String, _ args: [String: Any] = [:]) {
        guard let client = current else { postFailure(); return }
        do {
            _ = try client.request(op, args)
        } catch {
            postFailure(client)
        }
    }
    static func sendAsync(_ op: String, _ args: [String: Any] = [:]) {
        guard let client = current else { postFailure(); return }
        ioQueue.async {
            do {
                _ = try client.request(op, args)
            } catch {
                postFailure(client)
            }
        }
    }
    /// Asks the launcher to stop this client's game process. The launcher owns the child Process.
    static func closeGame() {
        guard let client = current else { postFailure(); return }
        guard let handler = closeGameHandler else { postFailure(client); return }
        handler(client)
    }
    static func sendQuit(directory: URL, timeout: TimeInterval = 0.6) {
        let targetDir = directory.standardizedFileURL
        let active = current
        ioQueue.async {
            if let active, active.directory.standardizedFileURL == targetDir {
                _ = try? active.request("quit", timeout: timeout)
            } else if let client = try? MacModifierClient(directory: targetDir) {
                _ = try? client.request("quit", timeout: timeout)
            }
        }
    }
    static func sendCoalesced(key: String, op: String, _ args: [String: Any] = [:]) {
        guard let client = current else { postFailure(); return }
        coalesceLock.lock()
        coalescedPending[key] = (client, op, args)
        let shouldSchedule = coalescedScheduled.insert(key).inserted
        coalesceLock.unlock()
        guard shouldSchedule else { return }
        ioQueue.async {
            while true {
                coalesceLock.lock()
                let next = coalescedPending.removeValue(forKey: key)
                if next == nil {
                    coalescedScheduled.remove(key)
                    coalesceLock.unlock()
                    return
                }
                coalesceLock.unlock()
                if let item = next {
                    do {
                        _ = try item.client.request(item.op, item.args)
                    } catch {
                        postFailure(item.client)
                    }
                }
            }
        }
    }

    struct ScreenshotResult: Equatable, Sendable {
        let ok: Bool
        let path: String?
        let error: String?

        var fileName: String? {
            guard let path, !path.isEmpty else { return nil }
            return URL(fileURLWithPath: path).lastPathComponent
        }

        static func parse(_ json: String?, fallbackPath: String? = nil) -> ScreenshotResult {
            guard let json, !json.isEmpty,
                  let data = json.data(using: .utf8),
                  let obj = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else {
                return ScreenshotResult(ok: false, path: nil, error: "failed")
            }
            let ok = (obj["ok"] as? NSNumber).map { CFGetTypeID($0) == CFBooleanGetTypeID() && $0.boolValue } ?? false
            let rawPath = (obj["path"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines)
            let resolvedPath = (rawPath?.isEmpty == false) ? rawPath : (ok ? fallbackPath : nil)
            let rawErr = (obj["error"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines)
            let err = (rawErr?.isEmpty == false) ? rawErr : (ok ? nil : "failed")
            return ScreenshotResult(ok: ok, path: resolvedPath, error: err)
        }
    }

    static func screenshotFileExtension(for engine: String) -> String {
        _ = engine
        return "png"
    }

    static func sanitizeScreenshotTitle(_ rawTitle: String) -> String {
        let trimmed = rawTitle.trimmingCharacters(in: .whitespacesAndNewlines)
        let forbidden = CharacterSet.whitespacesAndNewlines
            .union(.controlCharacters)
            .union(CharacterSet(charactersIn: "/\\:*?\"<>|"))
        var out = ""
        var lastWasUnderscore = false
        for scalar in trimmed.unicodeScalars {
            if forbidden.contains(scalar) {
                if !out.isEmpty && !lastWasUnderscore {
                    out.append("_")
                    lastWasUnderscore = true
                }
            } else {
                out.unicodeScalars.append(scalar)
                lastWasUnderscore = false
            }
            if out.count >= 48 { break }
        }
        let cleaned = out.trimmingCharacters(in: CharacterSet(charactersIn: "_."))
        return cleaned.isEmpty ? "Game" : cleaned
    }

    static func makeScreenshotFileName(engine: String, gameTitle: String, date: Date = Date()) -> String {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.dateFormat = "yyyyMMdd_HHmmss_SSS"
        let stamp = formatter.string(from: date)
        let title = sanitizeScreenshotTitle(gameTitle)
        let ext = screenshotFileExtension(for: engine)
        return "AliceHub_\(title)_\(stamp).\(ext)"
    }

    static func defaultScreenshotsDirectory() -> URL? {
        if let pictures = FileManager.default.urls(for: .picturesDirectory, in: .userDomainMask).first {
            return pictures.appendingPathComponent("AliceHub", isDirectory: true)
        }
        return fallbackScreenshotsDirectory()
    }

    static func fallbackScreenshotsDirectory() -> URL? {
        if let testRoot = ProcessInfo.processInfo.environment["ALICEHUB_TEST_DATA_DIR"], !testRoot.isEmpty {
            return URL(fileURLWithPath: testRoot, isDirectory: true)
                .appendingPathComponent("Screenshots", isDirectory: true)
        }
        return FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first?
            .appendingPathComponent("AliceHub", isDirectory: true)
            .appendingPathComponent("Screenshots", isDirectory: true)
    }

    private static func prepareScreenshotsDirectory(override: URL?) -> URL? {
        let fm = FileManager.default
        if let override {
            do {
                try fm.createDirectory(at: override, withIntermediateDirectories: true)
                return override
            } catch {
                return nil
            }
        }
        let candidates = [defaultScreenshotsDirectory(), fallbackScreenshotsDirectory()].compactMap { $0 }
        for dir in candidates {
            do {
                try fm.createDirectory(at: dir, withIntermediateDirectories: true)
                return dir
            } catch {
                continue
            }
        }
        return nil
    }

    func takeScreenshot(path: String, timeout: TimeInterval = 12.0) async throws -> ScreenshotResult {
        guard !path.isEmpty else {
            return ScreenshotResult(ok: false, path: nil, error: "invalid_path")
        }
        return try await withCheckedThrowingContinuation { (continuation: CheckedContinuation<ScreenshotResult, Error>) in
            Self.ioQueue.async {
                do {
                    let reply = try self.request("screenshot", ["path": path], timeout: timeout)
                    guard let json = reply["json"] as? String else {
                        throw CocoaError(.coderReadCorrupt)
                    }
                    continuation.resume(returning: ScreenshotResult.parse(json, fallbackPath: path))
                } catch {
                    continuation.resume(throwing: error)
                }
            }
        }
    }

    func takeCleanScreenshot(engine overrideEngine: String? = nil, gameTitle: String, directory: URL? = nil, timeout: TimeInterval = 12.0) async -> ScreenshotResult {
        guard let folder = Self.prepareScreenshotsDirectory(override: directory) else {
            return ScreenshotResult(ok: false, path: nil, error: "mkdir_failed")
        }
        let targetEngine = (overrideEngine?.isEmpty == false) ? overrideEngine! : engine
        let target = folder.appendingPathComponent(Self.makeScreenshotFileName(engine: targetEngine, gameTitle: gameTitle))
        do {
            return try await takeScreenshot(path: target.path, timeout: timeout)
        } catch {
            return ScreenshotResult(ok: false, path: nil, error: "timeout")
        }
    }

    static func takeCleanScreenshot(engine: String? = nil, gameTitle: String, directory: URL? = nil, timeout: TimeInterval = 12.0) async -> ScreenshotResult {
        guard let client = current else {
            return ScreenshotResult(ok: false, path: nil, error: "not_connected")
        }
        return await client.takeCleanScreenshot(engine: engine, gameTitle: gameTitle, directory: directory, timeout: timeout)
    }

    static func takeCleanScreenshotSync(engine: String? = nil, gameTitle: String, directory: URL? = nil, timeout: TimeInterval = 12.0) -> ScreenshotResult {
        guard let client = current else {
            return ScreenshotResult(ok: false, path: nil, error: "not_connected")
        }
        guard let folder = prepareScreenshotsDirectory(override: directory) else {
            return ScreenshotResult(ok: false, path: nil, error: "mkdir_failed")
        }
        let targetEngine = (engine?.isEmpty == false) ? engine! : client.engine
        let target = folder.appendingPathComponent(makeScreenshotFileName(engine: targetEngine, gameTitle: gameTitle))
        do {
            let reply = try client.request("screenshot", ["path": target.path], timeout: timeout)
            guard let json = reply["json"] as? String else {
                return ScreenshotResult(ok: false, path: nil, error: "failed")
            }
            return ScreenshotResult.parse(json, fallbackPath: target.path)
        } catch {
            return ScreenshotResult(ok: false, path: nil, error: "timeout")
        }
    }

    static func hotReloadGamepad(json: String) {
        guard let client = current, client.engine == "system4" || client.engine == "system35" else { return }
        sendCoalesced(key: "gamepad", op: "gamepad", ["json": json])
    }

    static func setUpscaler(_ config: [String: Any]) {
        guard let client = current, client.engine == "system4" || client.engine == "system35" else { return }
        sendCoalesced(key: "upscaler", op: "setUpscaler", ["config": config])
    }
}
