import Foundation

func macLocalized(_ key: String) -> String {
    HubLanguage.current.text(key, table: "MacOS")
}

func macText(_ traditional: String, _ english: String) -> String {
    let translated = macLocalized(traditional)
    if translated != traditional || [.chinese, .traditionalChinese].contains(HubLanguage.current.resolved()) { return translated }
    return english
}
