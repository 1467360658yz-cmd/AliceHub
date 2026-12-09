import Foundation
@main struct PreferencesChecks {
    static func main() {
        let name = "alicehub-preference-test-" + UUID().uuidString
        let legacyName = "alicehub-legacy-preference-test-" + UUID().uuidString
        let defaults = UserDefaults(suiteName: name)!
        let legacy = UserDefaults(suiteName: legacyName)!
        defer {
            defaults.removePersistentDomain(forName: name)
            legacy.removePersistentDomain(forName: legacyName)
        }
        legacy.setPersistentDomain([
            "hub.language": "zh-Hans",
            "hub.privacy.label": "⌃⌥⌘P",
            "mac.favorites": ["Rance10"],
            "modifier.speed.rance10": 200,
            "gamepad.global": "{\"a\":1}",
            "gamepad.game.rance10": "{\"b\":2}",
            "gameSortMode": "recent",
            "NSWindow Frame Main": "0 0 100 100",
        ], forName: legacyName)
        defaults.set("ja", forKey: "hub.language")
        // Simulate a user who already ran an earlier v1 migration missing gamepad.* / gameSortMode.
        defaults.set(true, forKey: "hub.migratedNativeBundleID")
        MacPreferences.migrate(defaults: defaults, from: legacyName)
        precondition(defaults.string(forKey: "hub.language") == "ja", "Existing value must not be overwritten")
        precondition(defaults.string(forKey: "hub.privacy.label") == "⌃⌥⌘P")
        precondition(defaults.stringArray(forKey: "mac.favorites") == ["Rance10"])
        precondition(defaults.integer(forKey: "modifier.speed.rance10") == 200)
        precondition(defaults.string(forKey: "gamepad.global") == "{\"a\":1}")
        precondition(defaults.string(forKey: "gamepad.game.rance10") == "{\"b\":2}")
        precondition(defaults.string(forKey: "gameSortMode") == "recent")
        precondition(defaults.object(forKey: "NSWindow Frame Main") == nil, "Unrelated AppKit keys must not be migrated")
        precondition(defaults.bool(forKey: "hub.migratedNativeBundleID"))
        precondition(defaults.bool(forKey: "hub.migratedNativeBundleID.v2"))
        defaults.set("en", forKey: "hub.language")
        defaults.set("name", forKey: "gameSortMode")
        MacPreferences.migrate(defaults: defaults, from: legacyName)
        precondition(defaults.string(forKey: "hub.language") == "en")
        precondition(defaults.string(forKey: "gameSortMode") == "name")
        print("PASS: preference migration copies gamepad/sort/hub/mac/modifier keys, preserves current values, and is idempotent")
    }
}
