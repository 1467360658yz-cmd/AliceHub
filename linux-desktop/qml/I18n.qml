pragma Singleton
import QtQuick

// Equivalent of Windows Strings.T(lang, zh, en, ja) / hub_tr(zh, ja, en): three languages inline at the call site.
// Reading Prefs.effectiveLanguage inside the function makes every binding that calls tr() re-evaluate on language change.
QtObject {
    function tr(zh, en, ja) {
        const l = Prefs.effectiveLanguage
        return l === "zh" ? zh : (l === "ja" ? ja : en)
    }
}
