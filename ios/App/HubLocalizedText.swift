import SwiftUI

@propertyWrapper
struct HubLocalizedText: DynamicProperty {
    @Environment(\.locale) private var locale
    #if os(macOS)
    @AppStorage(HubLanguage.storageKey) private var selectedLanguage = HubLanguage.system.rawValue
    #endif

    var wrappedValue: Self { self }

    var language: HubLanguage {
        #if os(macOS)
        // Presented macOS views may receive the system locale instead of the window override.
        return (HubLanguage(rawValue: selectedLanguage) ?? .system).resolved()
        #else
        return HubLanguage(locale: locale)
        #endif
    }

    func callAsFunction(_ key: String, _ arguments: CVarArg...) -> String {
        language.text(key, arguments: arguments)
    }
}
