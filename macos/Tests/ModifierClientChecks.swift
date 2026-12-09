import Foundation
@main struct ModifierClientChecks {
    static func main() throws {
        let first = try MacModifierClient.connect(directory: URL(fileURLWithPath: CommandLine.arguments[1]))
        let second = try MacModifierClient.connect(directory: URL(fileURLWithPath: CommandLine.arguments[2]))
        precondition(first.engine == "system4" && second.engine == "system35")
        precondition(!first.initialStateJSON.isEmpty && !second.initialStateJSON.isEmpty)
        MacModifierClient.current = first
        MacModifierClient.send("setLocks", ["game": 6, "mask": 23])
        precondition(MacModifierClient.number("getLocks", ["game": 6]) == 23)
        precondition(MacModifierClient.readNumber("getLocks", ["game": 999]) == nil, "Invalid game must return nil instead of 0")
        for speed in [120, 150, 225, 300] {
            MacModifierClient.sendCoalesced(key: "speed", op: "speed", ["speed": speed])
        }
        let deadline = Date().addingTimeInterval(2.0)
        var observedSpeed = 0
        while Date() < deadline {
            if let controls = try? first.request("getControls"), let s = controls["speed"] as? Int, s == 300 {
                observedSpeed = s; break
            }
            Thread.sleep(forTimeInterval: 0.02)
        }
        precondition(observedSpeed == 300, "Coalesced speed update did not reach final value (got \(observedSpeed))")
        MacModifierClient.current = second
        MacModifierClient.send("setLocks", ["mask": 12])
        precondition(MacModifierClient.number("getLocks") == 12)
        let retained = try first.request("getLocks", ["game": 6])
        precondition((retained["value"] as? NSNumber)?.intValue == 23)
        MacModifierClient.current = nil
        precondition(MacModifierClient.state() == nil)
        precondition(MacModifierClient.readNumber("getLocks") == nil)
        print("PASS: Swift client routing, retained endpoint isolation, coalesced async writes, nil-on-error reads, and closed selection")
    }
}
