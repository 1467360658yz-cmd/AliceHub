import Foundation
@main struct PreferencesChecks {
    static func main() {
        let legacyName = "alicehub-legacy-preference-test-" + UUID().uuidString
        let firstName = "alicehub-preference-first-" + UUID().uuidString
        let upgradeName = "alicehub-preference-upgrade-" + UUID().uuidString
        let legacy = UserDefaults(suiteName: legacyName)!
        let first = UserDefaults(suiteName: firstName)!
        let upgraded = UserDefaults(suiteName: upgradeName)!
        defer {
            legacy.removePersistentDomain(forName: legacyName)
            first.removePersistentDomain(forName: firstName)
            upgraded.removePersistentDomain(forName: upgradeName)
        }
        legacy.setPersistentDomain([
            "hub.language": "zh-Hans",
            "hub.privacy.label": "⌃⌥⌘P",
            "hub.saveSyncBookmark": Data("legacy-bookmark".utf8),
            "hub.saveSyncFolderID": "legacy-folder-id",
            "mac.favorites": ["Rance10"],
            "modifier.speed.rance10": 200,
            "gamepad.global": "{\"a\":1}",
            "gamepad.game.rance10": "{\"b\":2}",
            "gameSortMode": "recent",
            "NSWindow Frame Main": "0 0 100 100",
        ], forName: legacyName)

        // 1. First-time migration copies hub/mac/modifier/gamepad/gameSortMode without overwriting existing keys.
        first.set("ja", forKey: "hub.language")
        MacPreferences.migrate(defaults: first, from: legacyName)
        precondition(first.string(forKey: "hub.language") == "ja", "Existing value must not be overwritten")
        precondition(first.string(forKey: "hub.privacy.label") == "⌃⌥⌘P")
        precondition(first.data(forKey: "hub.saveSyncBookmark") == Data("legacy-bookmark".utf8))
        precondition(first.string(forKey: "hub.saveSyncFolderID") == "legacy-folder-id")
        precondition(first.stringArray(forKey: "mac.favorites") == ["Rance10"])
        precondition(first.integer(forKey: "modifier.speed.rance10") == 200)
        precondition(first.string(forKey: "gamepad.global") == "{\"a\":1}")
        precondition(first.string(forKey: "gamepad.game.rance10") == "{\"b\":2}")
        precondition(first.string(forKey: "gameSortMode") == "recent")
        precondition(first.object(forKey: "NSWindow Frame Main") == nil, "Unrelated AppKit keys must not be migrated")
        precondition(first.bool(forKey: "hub.migratedNativeBundleID"))
        precondition(first.bool(forKey: "hub.migratedNativeBundleID.v2"))
        first.set("en", forKey: "hub.language")
        first.set("name", forKey: "gameSortMode")
        MacPreferences.migrate(defaults: first, from: legacyName)
        precondition(first.string(forKey: "hub.language") == "en")
        precondition(first.string(forKey: "gameSortMode") == "name")

        // 2. Upgrading after v1 migration must backfill ONLY gamepad.* and gameSortMode,
        //    never reactivating user-cleared save sync or other hub/mac/modifier keys.
        upgraded.set(true, forKey: "hub.migratedNativeBundleID")
        upgraded.set("ja", forKey: "hub.language")
        MacPreferences.migrate(defaults: upgraded, from: legacyName)
        precondition(upgraded.string(forKey: "hub.language") == "ja")
        precondition(upgraded.object(forKey: "hub.saveSyncBookmark") == nil, "Cleared save sync bookmark must not be restored on v2 backfill")
        precondition(upgraded.object(forKey: "hub.saveSyncFolderID") == nil, "Cleared save sync folder ID must not be restored on v2 backfill")
        precondition(upgraded.object(forKey: "hub.privacy.label") == nil, "Cleared hub.* keys must not be restored on v2 backfill")
        precondition(upgraded.object(forKey: "mac.favorites") == nil, "Cleared mac.* keys must not be restored on v2 backfill")
        precondition(upgraded.object(forKey: "modifier.speed.rance10") == nil, "Cleared modifier.* keys must not be restored on v2 backfill")
        precondition(upgraded.string(forKey: "gamepad.global") == "{\"a\":1}")
        precondition(upgraded.string(forKey: "gamepad.game.rance10") == "{\"b\":2}")
        precondition(upgraded.string(forKey: "gameSortMode") == "recent")
        precondition(upgraded.bool(forKey: "hub.migratedNativeBundleID.v2"))
        print("PASS: preference migration handles first-time copy, v2 gamepad/sort-only backfill without reviving cleared sync keys, and idempotency")
    }
}
