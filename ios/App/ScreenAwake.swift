import Foundation

#if os(iOS)
import Darwin
import UIKit

/// Keeps the screen awake while a game is running.
///
/// `UIApplication.isIdleTimerDisabled` is Apple's documented, permission-free way to
/// prevent the system from dimming and locking the display during gameplay. It is
/// restored when the game ends, so the hub and other apps can sleep normally.
enum HubScreenAwake {
    static let storageKey = "hub.keepScreenOn"

    /// Defaults to on to match the existing always-awake behavior of the other game clients.
    static var isEnabled: Bool {
        guard UserDefaults.standard.object(forKey: storageKey) != nil else { return true }
        return UserDefaults.standard.bool(forKey: storageKey)
    }

    /// Applies the setting to the game session and returns the previous value to restore.
    @MainActor
    static func beginGame() -> Bool {
        let previous = UIApplication.shared.isIdleTimerDisabled
        UIApplication.shared.isIdleTimerDisabled = isEnabled
        return previous
    }

    @MainActor
    static func restore(_ previous: Bool) {
        UIApplication.shared.isIdleTimerDisabled = previous
    }

    /// Applies a live change made from the in-game modifier menu.
    @MainActor
    static func applyEnabled(_ enabled: Bool) {
        setenv("SDL_VIDEO_ALLOW_SCREENSAVER", enabled ? "0" : "1", 1)
        if enabled {
            SDL_DisableScreenSaver()
        } else {
            SDL_EnableScreenSaver()
        }
        UIApplication.shared.isIdleTimerDisabled = enabled
    }
}
#endif
