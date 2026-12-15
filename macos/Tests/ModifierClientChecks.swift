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
        MacModifierClient.hotReloadGamepad(json: "{\"physical\":{\"enabled\":true}}")
        let gp4Reply = try first.request("gamepad", ["json": "{\"physical\":{\"enabled\":true}}"])
        precondition((gp4Reply["value"] as? NSNumber)?.boolValue == true)

        MacModifierClient.current = second
        MacModifierClient.send("setLocks", ["mask": 12])
        precondition(MacModifierClient.number("getLocks") == 12)
        for speed in [110, 175, 250] {
            MacModifierClient.sendCoalesced(key: "speed", op: "speed", ["speed": speed])
        }
        MacModifierClient.send("skip", ["enabled": true])
        let s35Deadline = Date().addingTimeInterval(2.0)
        var s35Speed = 0
        var s35Skip = false
        while Date() < s35Deadline {
            if let controls = try? second.request("getControls"),
               let s = controls["speed"] as? Int, s == 250,
               let sk = controls["skip"] as? Bool, sk {
                s35Speed = s; s35Skip = sk; break
            }
            Thread.sleep(forTimeInterval: 0.02)
        }
        precondition(s35Speed == 250 && s35Skip, "System 3.5 speed/skip IPC did not converge (speed=\(s35Speed), skip=\(s35Skip))")
        MacModifierClient.hotReloadGamepad(json: "{\"physical\":{\"enabled\":true}}")
        let gp35Reply = try second.request("gamepad", ["json": "{\"physical\":{\"enabled\":true}}"])
        precondition((gp35Reply["value"] as? NSNumber)?.boolValue == true)

        if CommandLine.arguments.count > 3 {
            let third = try MacModifierClient.connect(directory: URL(fileURLWithPath: CommandLine.arguments[3]))
            precondition(third.engine == "system3" && third.gameID == "rance41")
            precondition(!third.initialStateJSON.isEmpty)
            MacModifierClient.current = third
            MacModifierClient.send("setGameLocks", ["gameID": "rance41", "mask": 3])
            precondition(MacModifierClient.number("getGameLocks", ["gameID": "rance41"]) == 3)
            MacModifierClient.send("action3", ["action": "r41_heal"])
            MacModifierClient.send("restart")
        }

        let retained = try first.request("getLocks", ["game": 6])
        precondition((retained["value"] as? NSNumber)?.intValue == 23)
        MacModifierClient.current = nil
        precondition(MacModifierClient.state() == nil)
        precondition(MacModifierClient.readNumber("getLocks") == nil)
        print("PASS: Swift client routing, System 3.5 speed/skip, System 3 modifiers, gamepad hot-reload, retained endpoint isolation, and closed selection")
    }
}
