"""Keep upstream modifier panels; replace only the process-local bridge."""
from checked_replace import replace_required
def adapt_modifier(s, block):
 replacements = {
 '    static var configURL:': '    static var configURL: URL { MacPaths.root.appendingPathComponent("modifier_config.json") }',
 '    static func prepareForLaunch(': '    static func prepareForLaunch(gameID: String, fontID: String = "default") { displayScaleGame = gameID; displayScaleEngine = .system4; activeGameID = gameID; activeEngine = .system4; activeFontID = fontID.isEmpty ? "default" : fontID }',
 '    static func applyDisplayScale(': '    static func applyDisplayScale(for gameID: String, preview: (GameDisplayScale, Int)? = nil) {\n        guard displayScaleGame == gameID else { return }\n        let targetEngine = displayScaleEngine ?? activeEngine ?? .system4\n        guard targetEngine == .system4 || targetEngine == .system35 else { return }\n        func percent(_ scale: GameDisplayScale) -> Int { preview?.0 == scale ? scale.clamped(preview!.1) : scale.percent(for: gameID) }\n        MacModifierClient.sendCoalesced(key: "scale", op: "scale", ["font": percent(.font), "scrollbar": percent(.scrollbar)])\n    }',
 '    static func applyFontAdjustments(': '''    static func applyFontAdjustments(for gameID: String, fontID: String? = nil, config: FontAdjustmentConfig? = nil) {
        guard displayScaleGame == gameID else { return }
        let targetEngine = displayScaleEngine ?? activeEngine ?? .system4
        guard targetEngine == .system4 || targetEngine == .system35 else { return }
        let fid = (fontID?.isEmpty == false) ? fontID! : activeFontID
        let resolved = (config ?? FontAdjustmentStore.load(for: gameID, fontID: fid)).normalized()
        MacModifierClient.sendCoalesced(key: "fontAdjustments", op: "fontAdjustments", [
            "font": resolved.fontSizePercent,
            "letterSpacing": resolved.letterSpacingPercent,
            "lineSpacing": resolved.lineSpacingPercent,
            "overflowGuard": resolved.overflowGuard,
        ])
    }''',
 '    static func configureAiTranslation(': '    static func configureAiTranslation(for engine: ModifierEngine, active: Bool) { AiTranslateSessionBridge.shared.setActiveEngine(active ? engine.rawValue : nil) }',
 '    static func reloadSystem35Upscaler()': '    static func reloadSystem35Upscaler() { MacModifierClient.sendAsync("reloadUpscaler") }',
 '    static func reloadSystem35Upscaler(for ': '    static func reloadSystem35Upscaler(for gameID: String, defaults: UserDefaults = .standard) { reloadUpscaler(for: gameID, engine: .system35, defaults: defaults) }',
 '    static func reloadUpscaler(for ': '''    static func reloadUpscaler(for gameID: String, engine: ModifierEngine, defaults: UserDefaults = .standard) {
        let config = GameUpscaling.load(for: gameID, defaults: defaults)
        switch engine {
        case .system4, .system35:
            if let handler = MacModifierClient.reloadUpscalerHandler {
                handler(gameID, config.modifierPayload)
            } else {
                MacModifierClient.setUpscaler(config.modifierPayload)
            }
        case .system3:
            break
        }
    }''',
 '    static func gameSpeed(': '    static func gameSpeed(system35: Bool) -> Int {\n        guard let controls = try? MacModifierClient.current?.request("getControls"),\n              let speed = controls["speed"] as? Int, speed > 0 else { return defaultSpeedPct }\n        return clampedSpeed(speed)\n    }',
 '    static func setGameSpeed(': '    static func setGameSpeed(_ speed: Int, system35: Bool) { MacModifierClient.sendCoalesced(key: "speed", op: "speed", ["speed": clampedSpeed(speed)]) }',
 '    static func ctrlSkip(': '    static func ctrlSkip(system35: Bool) -> Bool { (try? MacModifierClient.current?.request("getControls")["skip"] as? Bool) ?? false }',
 '    static func setCtrlSkip(': '    static func setCtrlSkip(_ enabled: Bool, system35: Bool) { MacModifierClient.sendAsync("skip", ["enabled": enabled]) }',
 '    static func currentGame(': '    static func currentGame() -> ModifierGame? { games.first { $0.id == MacModifierClient.current?.gameID } }',
 '    static func system35LiveState(': '    static func system35LiveState() -> String? { MacModifierClient.current?.engine == "system35" ? MacModifierClient.current?.initialStateJSON : nil }',
 '    static func system3CurrentGameID(': '    static func system3CurrentGameID() -> String { MacModifierClient.current?.engine == "system3" ? (MacModifierClient.current?.gameID ?? "") : "" }',
 '    static func system3LiveState(': '    static func system3LiveState() -> String? { MacModifierClient.current?.engine == "system3" ? MacModifierClient.current?.initialStateJSON : nil }',
 '    static func system3LockMask(': '    static func system3LockMask(gameID: String) -> Int32 { MacModifierClient.number("getGameLocks", ["gameID": gameID]) }',
 '    static func setSystem3LockMask(': '    static func setSystem3LockMask(gameID: String, _ mask: Int32) { MacModifierClient.sendAsync("setGameLocks", ["gameID": gameID, "mask": mask]) }',
 '    static func applySystem3Action(': '    static func applySystem3Action(_ action: String) { MacModifierClient.sendAsync("action3", ["action": action]) }',
 '    private static func liveStateJSON(': '    private static func liveStateJSON() -> String? { MacModifierClient.state() }',
 '    static func lockMask(_ game:': '    static func lockMask(_ game: modifier_lock_game) -> Int32 { MacModifierClient.number("getLocks", ["game": game.rawValue]) }',
 '    static func setLockMask(_ game:': '    static func setLockMask(_ game: modifier_lock_game, _ mask: Int32) { MacModifierClient.sendAsync("setLocks", ["game": game.rawValue, "mask": mask]) }',
 '    static func lockMask(gameID:': '    static func lockMask(gameID: String) -> Int32 { MacModifierClient.number("getGameLocks", ["gameID": gameID]) }',
 '    static func setLockMask(gameID:': '    static func setLockMask(gameID: String, _ mask: Int32) { MacModifierClient.sendAsync("setGameLocks", ["gameID": gameID, "mask": mask]) }',
 '    static func send(': '    static func send(_ action: [String: Any]) { MacModifierClient.sendAsync("action", ["action": action]) }',
 '    static func restartGame(engine:': '    static func restartGame(engine: ModifierEngine) { MacModifierClient.sendAsync("restart") }',
 '    static func closeGame(': '    static func closeGame(engine: ModifierEngine) { MacModifierClient.closeGame() }',
 '    static func audioMixerState(': '    static func audioMixerState(isSystem35: Bool) -> AudioMixerState { AudioMixerState.parse(MacModifierClient.readJSON("getAudioMixer")) }',
 '    static func audioMixerStateAsync(': '    static func audioMixerStateAsync(isSystem35: Bool) async -> AudioMixerState { AudioMixerState.parse(await MacModifierClient.readJSONAsync("getAudioMixer")) }',
 '    static func setAudioMixer(': '''    static func setAudioMixer(isSystem35: Bool, master: Int, bgm: Int, se: Int, voice: Int, muteMask: UInt32) {
        MacModifierClient.setAudioMixer(
            master: min(150, max(0, master)),
            bgm: min(200, max(0, bgm)),
            se: min(200, max(0, se)),
            voice: min(200, max(0, voice)),
            muteMask: muteMask & 0x0F
        )
    }''',
 '    static func quickSaveList(': '    static func quickSaveList() -> QuickSaveList { QuickSaveList.parse(MacModifierClient.readJSON("quicksaveList")) }',
 '    static func quickSaveListAsync(': '    static func quickSaveListAsync() async -> QuickSaveList { QuickSaveList.parse(await MacModifierClient.readJSONAsync("quicksaveList")) }',
 '    static func quickSave(': '    static func quickSave(slot: Int) async -> QuickSaveResult { QuickSaveResult.parse(await MacModifierClient.quickSaveOp("quicksaveSave", slot: slot, timeout: 12.0), fallbackSlot: slot) }',
 '    static func quickLoad(': '    static func quickLoad(slot: Int) async -> QuickSaveResult { QuickSaveResult.parse(await MacModifierClient.quickSaveOp("quicksaveLoad", slot: slot, timeout: 12.0), fallbackSlot: slot) }',
 '    static func deleteQuickSave(': '    static func deleteQuickSave(slot: Int) -> QuickSaveResult { QuickSaveResult.parse(MacModifierClient.readJSON("quicksaveDelete", ["slot": slot]), fallbackSlot: slot) }',
 '    static func deleteQuickSaveAsync(': '    static func deleteQuickSaveAsync(slot: Int) async -> QuickSaveResult { QuickSaveResult.parse(await MacModifierClient.quickSaveOp("quicksaveDelete", slot: slot, timeout: 3.0), fallbackSlot: slot) }',
 '    static func defaultScreenshotsDirectory(': '    static func defaultScreenshotsDirectory() -> URL? { MacModifierClient.defaultScreenshotsDirectory() }',
 '    static func captureCleanScreenshot(': '''    static func captureCleanScreenshot(engine: ModifierEngine, gameTitle: String, directory: URL? = nil) -> CleanScreenshotResult {
        let res = MacModifierClient.takeCleanScreenshotSync(engine: engine.rawValue, gameTitle: gameTitle, directory: directory)
        return CleanScreenshotResult(ok: res.ok, path: res.path, error: res.error)
    }''',
 '    static func captureCleanScreenshotAsync(': '''    static func captureCleanScreenshotAsync(engine: ModifierEngine, gameTitle: String, directory: URL? = nil) async -> CleanScreenshotResult {
        let res = await MacModifierClient.takeCleanScreenshot(engine: engine.rawValue, gameTitle: gameTitle, directory: directory)
        return CleanScreenshotResult(ok: res.ok, path: res.path, error: res.error)
    }''',
 '    static func setStreamerMode(': '''    static func setStreamerModeAsync(_ enabled: Bool) async -> Int32? {
        guard let client = MacModifierClient.current else { MacModifierClient.postFailure(); return nil }
        return await withCheckedContinuation { (continuation: CheckedContinuation<Int32?, Never>) in
            MacModifierClient.ioQueue.async {
                do {
                    guard let current = (try client.request("getLocks", ["game": MODIFIER_LOCK_RANCE10.rawValue])["value"] as? NSNumber)?.int32Value else {
                        MacModifierClient.postFailure(client)
                        continuation.resume(returning: nil)
                        return
                    }
                    let updated = enabled ? (current & ~rance10StreamerModeBit) : (current | rance10StreamerModeBit)
                    let action: [String: Any] = enabled ? ["streamerMode": 1] : ["streamerMode": 0, "streamerPopup": true]
                    _ = try client.request("setLocks", ["game": MODIFIER_LOCK_RANCE10.rawValue, "mask": updated])
                    _ = try client.request("action", ["action": action])
                    continuation.resume(returning: updated)
                } catch {
                    MacModifierClient.postFailure(client)
                    continuation.resume(returning: nil)
                }
            }
        }
    }

    static func setStreamerMode(_ enabled: Bool) {
        Task { _ = await setStreamerModeAsync(enabled) }
    }''',
 }
 for start, replacement in replacements.items(): s=block(s,start,replacement)
 # Capture the endpoint before scheduling reads: closing/reopening never retargets a pending read.
 s=replace_required(s, '        var previous: String?', '        let client = MacModifierClient.current\n        var previous: String?')
 s=replace_required(s, '''                    let snapshot: String?
                    switch engine {
                    case .system35: snapshot = system35LiveState()
                    case .system3: snapshot = system3LiveState()
                    case .system4: snapshot = liveStateJSON()
                    }
                    continuation.resume(returning: snapshot)''', '                    continuation.resume(returning: client?.state())')
 return s
