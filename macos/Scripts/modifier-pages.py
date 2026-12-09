"""Keep upstream modifier panels; replace only the process-local bridge."""
from checked_replace import replace_required
def adapt_modifier(s, block):
 replacements = {
 '    static var configURL:': '    static var configURL: URL { MacPaths.root.appendingPathComponent("modifier_config.json") }',
 '    static func prepareForLaunch(': '    static func prepareForLaunch(gameID: String) { displayScaleGame = gameID }',
 '    static func applyDisplayScale(': '    static func applyDisplayScale(for gameID: String, preview: (GameDisplayScale, Int)? = nil) {\n        guard displayScaleGame == gameID else { return }\n        func percent(_ scale: GameDisplayScale) -> Int { preview?.0 == scale ? scale.clamped(preview!.1) : scale.percent(for: gameID) }\n        MacModifierClient.send("scale", ["font": percent(.font), "scrollbar": percent(.scrollbar)])\n    }',
 '    static func currentGame(': '    static func currentGame() -> ModifierGame? { games.first { $0.id == MacModifierClient.current?.gameID } }',
 '    static func system35LiveState(': '    static func system35LiveState() -> String? { MacModifierClient.current?.engine == "system35" ? MacModifierClient.state() : nil }',
 '    private static func liveStateJSON(': '    private static func liveStateJSON() -> String? { MacModifierClient.state() }',
 '    static func lockMask(_ game:': '    static func lockMask(_ game: modifier_lock_game) -> Int32 { MacModifierClient.number("getLocks", ["game": game.rawValue]) }',
 '    static func setLockMask(_ game:': '    static func setLockMask(_ game: modifier_lock_game, _ mask: Int32) { MacModifierClient.send("setLocks", ["game": game.rawValue, "mask": mask]) }',
 '    static func lockMask(gameID:': '    static func lockMask(gameID: String) -> Int32 { MacModifierClient.number("getGameLocks", ["gameID": gameID]) }',
 '    static func setLockMask(gameID:': '    static func setLockMask(gameID: String, _ mask: Int32) { MacModifierClient.send("setGameLocks", ["gameID": gameID, "mask": mask]) }',
 '    static func send(': '    static func send(_ action: [String: Any]) { MacModifierClient.send("action", ["action": action]) }',
 '    static func restartGame(': '    static func restartGame(system35: Bool) { MacModifierClient.send("restart") }',
 }
 for start, replacement in replacements.items(): s=block(s,start,replacement)
 # Capture the endpoint before scheduling reads: closing/reopening never retargets a pending read.
 s=replace_required(s, '        var previous: String?', '        let client = MacModifierClient.current\n        var previous: String?')
 s=replace_required(s, 'system35 ? system35LiveState() : liveStateJSON()', 'client?.state()')
 return s
