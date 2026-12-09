import Foundation
@main struct ModifierClientChecks {
    static func main() throws {
        let first = try MacModifierClient.connect(directory: URL(fileURLWithPath: CommandLine.arguments[1]))
        let second = try MacModifierClient.connect(directory: URL(fileURLWithPath: CommandLine.arguments[2]))
        precondition(first.engine == "system4" && second.engine == "system35")
        MacModifierClient.current = first
        MacModifierClient.send("setLocks", ["game": 6, "mask": 23])
        precondition(MacModifierClient.number("getLocks", ["game": 6]) == 23)
        MacModifierClient.current = second
        MacModifierClient.send("setLocks", ["mask": 12])
        precondition(MacModifierClient.number("getLocks") == 12)
        let retained = try first.request("getLocks", ["game": 6])
        precondition((retained["value"] as? NSNumber)?.intValue == 23)
        MacModifierClient.current = nil
        precondition(MacModifierClient.state() == nil)
        print("PASS: Swift client routing, retained endpoint isolation and closed selection")
    }
}
