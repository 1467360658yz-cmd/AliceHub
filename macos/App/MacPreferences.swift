import Foundation

enum MacPreferences {
    static func migrate(defaults: UserDefaults = .standard) {
        let marker = "hub.migratedNativeBundleID"
        guard !defaults.bool(forKey: marker) else { return }
        let old = defaults.persistentDomain(forName: "io.github.tomorrowx6.alicehub.macos.native") ?? [:]
        for (key, value) in old where ["hub.", "mac.", "modifier."].contains(where: key.hasPrefix) {
            if defaults.object(forKey: key) == nil { defaults.set(value, forKey: key) }
        }
        defaults.set(true, forKey: marker)
    }
}
