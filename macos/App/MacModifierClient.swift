import Foundation

/// One presented panel at a time; its immutable endpoint belongs to a single launch UUID.
final class MacModifierClient {
    private static let selectionLock = NSLock()
    private static var selected: MacModifierClient?
    static var current: MacModifierClient? {
        get { selectionLock.lock(); defer { selectionLock.unlock() }; return selected }
        set { selectionLock.lock(); defer { selectionLock.unlock() }; selected = newValue }
    }
    static let failure = Notification.Name("AliceHub.ModifierFailure")
    let directory: URL
    let engine: String
    let gameID: String
    private let lock = NSLock()

    init(directory: URL) throws {
        self.directory = directory
        engine = ""; gameID = ""
    }
    private init(directory: URL, engine: String, gameID: String) {
        self.directory = directory; self.engine = engine; self.gameID = gameID
    }
    static func connect(directory: URL) throws -> MacModifierClient {
        let probe = try MacModifierClient(directory: directory)
        let state = try probe.request("state")
        guard let engine = state["engine"] as? String else { throw CocoaError(.coderReadCorrupt) }
        return MacModifierClient(directory: directory, engine: engine, gameID: state["game"] as? String ?? "")
    }
    func request(_ op: String, _ arguments: [String: Any] = [:]) throws -> [String: Any] {
        lock.lock(); defer { lock.unlock() }
        let id = UUID().uuidString
        var body = arguments
        body["id"] = id; body["op"] = op; body["expires"] = Date().timeIntervalSince1970 + 1
        try JSONSerialization.data(withJSONObject: body).write(to: directory.appendingPathComponent("modifier-request.json"), options: .atomic)
        let end = ProcessInfo.processInfo.systemUptime + 1.2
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
    static func number(_ op: String, _ args: [String: Any] = [:]) -> Int32 {
        (try? current?.request(op, args)["value"] as? NSNumber)?.int32Value ?? 0
    }
    static func send(_ op: String, _ args: [String: Any] = [:]) {
        do {
            guard let current else { throw CocoaError(.fileNoSuchFile) }
            _ = try current.request(op, args)
        } catch {
            DispatchQueue.main.async { NotificationCenter.default.post(name: failure, object: nil) }
        }
    }
}
