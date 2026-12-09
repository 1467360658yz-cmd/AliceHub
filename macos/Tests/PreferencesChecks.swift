import Foundation
@main struct PreferencesChecks {
    static func main() {
        let name = "alicehub-preference-test-" + UUID().uuidString
        let defaults = UserDefaults(suiteName: name)!
        defer { defaults.removePersistentDomain(forName: name) }
        defaults.set("ja", forKey: "hub.language")
        MacPreferences.migrate(defaults: defaults)
        precondition(defaults.string(forKey: "hub.language") == "ja")
        precondition(defaults.bool(forKey: "hub.migratedNativeBundleID"))
        defaults.set("en", forKey: "hub.language")
        MacPreferences.migrate(defaults: defaults)
        precondition(defaults.string(forKey: "hub.language") == "en")
        print("PASS: preference migration preserves current values and is idempotent")
    }
}
