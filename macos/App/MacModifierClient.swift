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

    static func hotReloadGamepad(json: String) {
        guard let client = current, client.engine == "system4" || client.engine == "system35" else { return }
        sendCoalesced(key: "gamepad", op: "gamepad", ["json": json])
    }
}
