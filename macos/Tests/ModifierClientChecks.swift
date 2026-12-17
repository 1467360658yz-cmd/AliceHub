import Foundation
@main struct ModifierClientChecks {
    private static func parseJSON(_ raw: String?) -> [String: Any] {
        guard let raw, let data = raw.data(using: .utf8),
              let obj = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return [:] }
        return obj
    }

    static func main() async throws {
        let first = try MacModifierClient.connect(directory: URL(fileURLWithPath: CommandLine.arguments[1]))
        let second = try MacModifierClient.connect(directory: URL(fileURLWithPath: CommandLine.arguments[2]))
        precondition(first.engine == "system4" && second.engine == "system35")
        precondition(!first.initialStateJSON.isEmpty && !second.initialStateJSON.isEmpty)
        MacModifierClient.current = first
        var closeRequests = 0
        var closeDirectory: URL?
        MacModifierClient.closeGameHandler = { client in
            closeRequests += 1
            closeDirectory = client.directory
        }
        MacModifierClient.closeGame()
        precondition(closeRequests == 1 && closeDirectory == first.directory)
        MacModifierClient.closeGameHandler = nil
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
            try await Task.sleep(nanoseconds: 20_000_000)
        }
        precondition(observedSpeed == 300, "Coalesced speed update did not reach final value (got \(observedSpeed))")
        MacModifierClient.hotReloadGamepad(json: "{\"physical\":{\"enabled\":true}}")
        let gp4Reply = try first.request("gamepad", ["json": "{\"physical\":{\"enabled\":true}}"])
        precondition((gp4Reply["value"] as? NSNumber)?.boolValue == true)

        let initialMix4 = parseJSON(await MacModifierClient.readJSONAsync("getAudioMixer"))
        precondition(initialMix4["supported"] as? Bool == true)
        MacModifierClient.setAudioMixer(master: 90, bgm: 120, se: 80, voice: 110, muteMask: 2)
        let mix4Deadline = Date().addingTimeInterval(2.0)
        var mix4Reached = false
        while Date() < mix4Deadline {
            let cur = parseJSON((try? first.request("getAudioMixer"))?["json"] as? String)
            if cur["master"] as? Int == 90 && cur["bgm"] as? Int == 120 && cur["se"] as? Int == 80 && cur["voice"] as? Int == 110 && cur["muteMask"] as? Int == 2 {
                mix4Reached = true; break
            }
            try await Task.sleep(nanoseconds: 20_000_000)
        }
        precondition(mix4Reached, "Coalesced System 4 audio mixer update did not reach final value")

        let qsList4 = parseJSON(await MacModifierClient.readJSONAsync("quicksaveList"))
        precondition(qsList4["supported"] as? Bool == true && qsList4["maxSlots"] as? Int == 10)
        for slot in [2, 10] {
            let qsSave4 = parseJSON(await MacModifierClient.quickSaveOp("quicksaveSave", slot: slot, timeout: 12.0))
            precondition(qsSave4["ok"] as? Bool == true && qsSave4["slot"] as? Int == slot)
            let qsLoad4 = parseJSON(await MacModifierClient.quickSaveOp("quicksaveLoad", slot: slot, timeout: 12.0))
            precondition(qsLoad4["ok"] as? Bool == true && qsLoad4["slot"] as? Int == slot)
            let qsDel4 = parseJSON(await MacModifierClient.quickSaveOp("quicksaveDelete", slot: slot, timeout: 3.0))
            precondition(qsDel4["ok"] as? Bool == true && qsDel4["slot"] as? Int == slot)
        }

        let shotDir = FileManager.default.temporaryDirectory.appendingPathComponent("AliceHubShotCheck-\(UUID().uuidString)", isDirectory: true)
        defer { try? FileManager.default.removeItem(at: shotDir) }
        try FileManager.default.createDirectory(at: shotDir, withIntermediateDirectories: true)
        let directShotPath = shotDir.appendingPathComponent("direct.png").path
        let directShot = try await first.takeScreenshot(path: directShotPath)
        precondition(directShot.ok && directShot.path == directShotPath && directShot.error == nil)
        precondition(FileManager.default.fileExists(atPath: directShotPath))
        let emptyPathShot = try await first.takeScreenshot(path: "")
        precondition(!emptyPathShot.ok && emptyPathShot.error == "invalid_path")
        let clean4 = await first.takeCleanScreenshot(gameTitle: "Rance X / Test", directory: shotDir)
        precondition(clean4.ok && clean4.error == nil)
        let clean4Name = clean4.fileName ?? ""
        precondition(clean4Name.hasPrefix("AliceHub_Rance_X_Test_") && clean4Name.hasSuffix(".png"))
        precondition(clean4.path.map { FileManager.default.fileExists(atPath: $0) } == true)

        // System 4 live upscaling hot-reload via MacModifierClient.setUpscaler
        let up4ReloadsBefore = parseJSON(first.state())["upscalerReloads"] as? Int ?? -1
        precondition(up4ReloadsBefore >= 0)
        MacModifierClient.setUpscaler([
            "mode": "anime4k",
            "strength": 120,
            "deblur": 40,
            "edgeThreshold": 15,
            "softness": 0,
            "antiRing": 1,
            "vibrance": 10,
            "gamma": 100,
            "minScale": 110,
        ])
        let up4Deadline = Date().addingTimeInterval(2.0)
        var up4Converged = false
        while Date() < up4Deadline {
            let st = parseJSON(first.state())
            if (st["upscalerMode"] as? String) == "anime4k",
               let count = st["upscalerReloads"] as? Int, count > up4ReloadsBefore {
                up4Converged = true; break
            }
            try await Task.sleep(nanoseconds: 20_000_000)
        }
        precondition(up4Converged, "System 4 coalesced setUpscaler IPC did not converge")
        let up4DirectReply = try first.request("setUpscaler", ["config": ["mode": "fsr", "strength": 95]])
        precondition((up4DirectReply["value"] as? NSNumber)?.boolValue == true)
        precondition(parseJSON(first.state())["upscalerMode"] as? String == "fsr")
        let up4ReloadReply = try first.request("reloadUpscaler")
        precondition((up4ReloadReply["value"] as? NSNumber)?.boolValue == true)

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
            try await Task.sleep(nanoseconds: 20_000_000)
        }
        precondition(s35Speed == 250 && s35Skip, "System 3.5 speed/skip IPC did not converge (speed=\(s35Speed), skip=\(s35Skip))")
        MacModifierClient.hotReloadGamepad(json: "{\"physical\":{\"enabled\":true}}")
        let gp35Reply = try second.request("gamepad", ["json": "{\"physical\":{\"enabled\":true}}"])
        precondition((gp35Reply["value"] as? NSNumber)?.boolValue == true)

        let initialMix35 = parseJSON(await MacModifierClient.readJSONAsync("getAudioMixer"))
        precondition(initialMix35["supported"] as? Bool == true)
        MacModifierClient.setAudioMixer(master: 75, bgm: 50, se: 100, voice: 100, muteMask: 1)
        let mix35Deadline = Date().addingTimeInterval(2.0)
        var mix35Reached = false
        while Date() < mix35Deadline {
            let cur = parseJSON((try? second.request("getAudioMixer"))?["json"] as? String)
            if cur["master"] as? Int == 75 && cur["bgm"] as? Int == 50 && cur["muteMask"] as? Int == 1 {
                mix35Reached = true; break
            }
            try await Task.sleep(nanoseconds: 20_000_000)
        }
        precondition(mix35Reached, "Coalesced System 3.5 audio mixer update did not reach final value")
        let qsList35 = parseJSON(await MacModifierClient.readJSONAsync("quicksaveList"))
        precondition(qsList35["supported"] as? Bool == false)
        let qsSave35 = parseJSON(await MacModifierClient.quickSaveOp("quicksaveSave", slot: 1, timeout: 12.0))
        precondition(qsSave35["ok"] as? Bool == false && qsSave35["error"] as? String == "unsupported")

        let scale35Reply = try second.request("scale", ["font": 130, "scrollbar": 100])
        precondition((scale35Reply["value"] as? NSNumber)?.boolValue == true)
        for font in [90, 115, 145] {
            MacModifierClient.sendCoalesced(key: "scale", op: "scale", ["font": font, "scrollbar": 100])
        }
        let up35Before = parseJSON(second.state())["upscalerReloads"] as? Int ?? -1
        precondition(up35Before >= 0)
        MacModifierClient.setUpscaler(["mode": "anime4k", "strength": 115, "deblur": 25])
        let up35Deadline = Date().addingTimeInterval(2.0)
        var up35Reached = false
        while Date() < up35Deadline {
            let st = parseJSON(second.state())
            if st["upscalerMode"] as? String == "anime4k",
               let reloads = st["upscalerReloads"] as? Int, reloads > up35Before {
                up35Reached = true; break
            }
            try await Task.sleep(nanoseconds: 20_000_000)
        }
        precondition(up35Reached, "System 3.5 setUpscaler IPC did not converge")
        let actionsBeforeReload = parseJSON(second.state())["actions"] as? Int ?? -1
        precondition(actionsBeforeReload >= 0)
        MacModifierClient.sendAsync("reloadUpscaler")
        let reloadDeadline = Date().addingTimeInterval(2.0)
        var actionsAfterReload = actionsBeforeReload
        while Date() < reloadDeadline {
            if let count = parseJSON(second.state())["actions"] as? Int, count > actionsBeforeReload {
                actionsAfterReload = count; break
            }
            try await Task.sleep(nanoseconds: 20_000_000)
        }
        precondition(actionsAfterReload == actionsBeforeReload + 1, "System 3.5 reloadUpscaler IPC did not converge (before=\(actionsBeforeReload), after=\(actionsAfterReload))")

        let clean35 = await second.takeCleanScreenshot(gameTitle: "Kichikuou", directory: shotDir)
        precondition(clean35.ok && clean35.error == nil)
        let clean35Name = clean35.fileName ?? ""
        precondition(clean35Name.hasPrefix("AliceHub_Kichikuou_") && clean35Name.hasSuffix(".png"))
        precondition(clean35.path.map { FileManager.default.fileExists(atPath: $0) } == true)

        if CommandLine.arguments.count > 3 {
            let third = try MacModifierClient.connect(directory: URL(fileURLWithPath: CommandLine.arguments[3]))
            precondition(third.engine == "system3" && third.gameID == "rance41")
            precondition(!third.initialStateJSON.isEmpty)
            MacModifierClient.current = third
            MacModifierClient.send("setGameLocks", ["gameID": "rance41", "mask": 3])
            precondition(MacModifierClient.number("getGameLocks", ["gameID": "rance41"]) == 3)
            MacModifierClient.send("action3", ["action": "r41_heal"])
            MacModifierClient.send("restart")
            let clean3 = await third.takeCleanScreenshot(gameTitle: "Rance 4.1", directory: shotDir)
            precondition(clean3.ok && clean3.error == nil)
            let clean3Name = clean3.fileName ?? ""
            precondition(clean3Name.hasPrefix("AliceHub_Rance_4.1_") && clean3Name.hasSuffix(".png"))
            precondition(clean3.path.map { FileManager.default.fileExists(atPath: $0) } == true)
        }

        let retained = try first.request("getLocks", ["game": 6])
        precondition((retained["value"] as? NSNumber)?.intValue == 23)
        MacModifierClient.current = nil
        precondition(MacModifierClient.state() == nil)
        precondition(MacModifierClient.readNumber("getLocks") == nil)
        precondition(MacModifierClient.readJSON("getAudioMixer") == nil)
        let nilAsyncMix = await MacModifierClient.readJSONAsync("getAudioMixer")
        precondition(nilAsyncMix == nil)
        let disconnectedShot = await MacModifierClient.takeCleanScreenshot(gameTitle: "Test", directory: shotDir)
        precondition(!disconnectedShot.ok && disconnectedShot.error == "not_connected")
        print("PASS: Swift client routing, System 3.5 speed/skip, System 3 modifiers, gamepad hot-reload, audio mixer, quicksave & clean screenshot IPC, retained endpoint isolation, and closed selection")
    }
}
