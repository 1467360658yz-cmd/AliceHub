import Foundation

func macText(_ traditional: String, _ english: String) -> String {
    switch HubLanguage.current.resolved() {
    case .chinese:
        return traditional.applyingTransform(StringTransform("Traditional-Simplified"), reverse: false) ?? traditional
    case .traditionalChinese: return traditional
    default: return english
    }
}

extension GameEngine {
    var executable: String {
        switch self { case .legacySystem3: return "system3"; case .system3: return "xsystem35"; case .system4: return "xsystem4" }
    }
    var label: String {
        switch self { case .legacySystem3: return "System 1–3"; case .system3: return "System 3.5–3.9"; case .system4: return "System 4" }
    }
}
