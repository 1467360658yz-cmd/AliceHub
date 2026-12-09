import Foundation

enum MacPreferences {
    static let legacyDomain = "io.github.tomorrowx6.alicehub.macos.native"

    static func migrate(defaults: UserDefaults = .standard, from domain: String = legacyDomain) {
        let markerV1 = "hub.migratedNativeBundleID"
        let markerV2 = "hub.migratedNativeBundleID.v2"
        guard !defaults.bool(forKey: markerV2) else { return }
        let firstMigration = !defaults.bool(forKey: markerV1)
        let old = defaults.persistentDomain(forName: domain) ?? [:]
        for (key, value) in old {
            let shouldCopy = key == "gameSortMode" || key.hasPrefix("gamepad.") ||
                (firstMigration && ["hub.", "mac.", "modifier."].contains(where: key.hasPrefix))
            if shouldCopy && defaults.object(forKey: key) == nil { defaults.set(value, forKey: key) }
        }
        defaults.set(true, forKey: markerV1)
        defaults.set(true, forKey: markerV2)
    }
}
