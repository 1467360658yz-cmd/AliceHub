import Foundation

enum MacPreferences {
    static let legacyDomain = "io.github.tomorrowx6.alicehub.macos.native"

    static func migrate(defaults: UserDefaults = .standard, from domain: String = legacyDomain) {
        let markerV1 = "hub.migratedNativeBundleID"
        let markerV2 = "hub.migratedNativeBundleID.v2"
        guard !defaults.bool(forKey: markerV2) else { return }
        let old = defaults.persistentDomain(forName: domain) ?? [:]
        for (key, value) in old where key == "gameSortMode" || ["hub.", "mac.", "modifier.", "gamepad."].contains(where: key.hasPrefix) {
            if defaults.object(forKey: key) == nil { defaults.set(value, forKey: key) }
        }
        defaults.set(true, forKey: markerV1)
        defaults.set(true, forKey: markerV2)
    }
}
