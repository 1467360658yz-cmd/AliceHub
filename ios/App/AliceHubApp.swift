import SwiftUI
import UIKit

@_cdecl("alicehub_ios_localize_modifier_button")
@MainActor
func alicehub_ios_localize_modifier_button(_ opaqueButton: UnsafeMutableRawPointer) {
    Unmanaged<UIButton>.fromOpaque(opaqueButton).takeUnretainedValue().accessibilityLabel = hubText("修改器")
}

@_cdecl("alicehub_ios_copy_localized_text")
func alicehub_ios_copy_localized_text(_ key: UnsafePointer<CChar>) -> UnsafeMutableRawPointer {
    Unmanaged.passRetained(hubText(String(cString: key)) as NSString).toOpaque()
}

final class LandscapeHostingController<Content: View>: UIHostingController<Content> {
    override var supportedInterfaceOrientations: UIInterfaceOrientationMask { .landscape }
}

final class AppDelegate: NSObject, UIApplicationDelegate {
    private var observers: [NSObjectProtocol] = []

    func application(_ application: UIApplication, didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]? = nil) -> Bool {
        UITableView.appearance().backgroundColor = UIColor(HubTheme.background)
        UITableViewCell.appearance().backgroundColor = UIColor(HubTheme.surface)
        let events: [(Notification.Name, () -> Void)] = [
            (UIScene.willDeactivateNotification, { SDL_OnApplicationWillResignActive() }),
            (UIScene.didEnterBackgroundNotification, { SDL_OnApplicationDidEnterBackground() }),
            (UIScene.willEnterForegroundNotification, { SDL_OnApplicationWillEnterForeground() }),
            (UIScene.didActivateNotification, { SDL_OnApplicationDidBecomeActive() })
        ]
        observers = events.map { name, callback in
            NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { _ in callback() }
        }
        observers.append(NotificationCenter.default.addObserver(forName: Notification.Name("AliceHubOpenManual"), object: nil, queue: .main) { note in
            guard let host = note.object as? UIViewController, host.presentedViewController == nil,
                  let path = note.userInfo?["path"] as? String else { return }
            let game = URL(fileURLWithPath: path).deletingLastPathComponent().deletingLastPathComponent()
            guard let manual = HubToolFiles.manual(in: game) else { return }
            weak var weakPanel: UIViewController?
            weak var engineWindow = host.view.window
            let restoreEngine = {
                guard let window = engineWindow else { return }
                window.makeKeyAndVisible()
                if #available(iOS 16.0, *) {
                    window.rootViewController?.setNeedsUpdateOfSupportedInterfaceOrientations()
                }
                if let wand = window.rootViewController?.view.viewWithTag(0x4D4F44) {
                    wand.superview?.bringSubviewToFront(wand)
                }
            }
            let panel = LandscapeHostingController(rootView: HubManualView(manual: manual, onDismiss: {
                weakPanel?.dismiss(animated: true, completion: restoreEngine)
            }).environment(\.locale, HubLanguage.current.locale))
            weakPanel = panel
            panel.modalPresentationStyle = .formSheet
            panel.isModalInPresentation = true
            host.present(panel, animated: true)
        })
        observers.append(NotificationCenter.default.addObserver(forName: Notification.Name("AliceHubOpenModifier"), object: nil, queue: .main) { note in
            guard let engine = note.object as? UIViewController else { return }
            var host = engine
            while let presented = host.presentedViewController { host = presented }
            weak var weakPanel: UIViewController?
            weak var engineWindow = engine.view.window
            let restoreEngine = {
                // Dismissal can hand key/front status back to the launcher window, hiding the engine and wand.
                guard let window = engineWindow else { return }
                window.makeKeyAndVisible()
                if #available(iOS 16.0, *) {
                    window.rootViewController?.setNeedsUpdateOfSupportedInterfaceOrientations()
                }
                if let wand = window.rootViewController?.view.viewWithTag(0x4D4F44) {
                    wand.superview?.bringSubviewToFront(wand)
                }
            }
            let panel = LandscapeHostingController(rootView: ModifierView(dismiss: {
                weakPanel?.dismiss(animated: true, completion: restoreEngine)
            }, editScale: { [weak engine] gameID, scale in
                weakPanel?.dismiss(animated: false) {
                    restoreEngine()
                    guard let engine else { return }
                    Self.presentScalePreview(on: engine, gameID: gameID, scale: scale, restoreEngine: restoreEngine)
                }
            }).environment(\.locale, HubLanguage.current.locale))
            weakPanel = panel
            panel.modalPresentationStyle = .formSheet
            panel.isModalInPresentation = true
            host.present(panel, animated: true)
        })
        return true
    }

    private static func presentScalePreview(on engine: UIViewController, gameID: String, scale: GameDisplayScale,
                                            restoreEngine: @escaping () -> Void) {
        weak var weakOverlay: UIViewController?
        let overlay = LandscapeHostingController(rootView: GameDisplayScaleEditor(
            scale: scale, initialPercent: scale.percent(for: gameID), live: true, preview: { value in
                ModifierBridge.applyDisplayScale(for: gameID, preview: (scale, value))
            }, finish: { value in
                if let value { scale.save(value, for: gameID) }
                ModifierBridge.applyDisplayScale(for: gameID)
                weakOverlay?.dismiss(animated: false, completion: restoreEngine)
            }
        ).modifier(HubAppearanceModifier()).environment(\.locale, HubLanguage.current.locale))
        weakOverlay = overlay
        overlay.view.backgroundColor = .clear
        overlay.view.accessibilityViewIsModal = true
        overlay.modalPresentationStyle = .overFullScreen
        overlay.isModalInPresentation = true
        engine.present(overlay, animated: false)
    }

    func applicationWillTerminate(_ application: UIApplication) { SDL_OnApplicationWillTerminate() }
    func applicationDidReceiveMemoryWarning(_ application: UIApplication) { SDL_OnApplicationDidReceiveMemoryWarning() }
}

@main
struct AliceHubApp: App {
    @UIApplicationDelegateAdaptor(AppDelegate.self) var delegate
    @AppStorage(HubLanguage.storageKey) private var language = HubLanguage.system.rawValue

    init() {
        AliceHubCDN.clearLegacyPreferences()
        GameLibrary.titleResolver = { url, base in
            ModOverlay.displayName(url, baseName: base)
        }
        GameLibrary.cnPatchResolver = { url in
            InstalledModInfo.read(url)?.kind == "cn_patch"
        }
        GameLibrary.catalogIDResolver = { game in
            OnlineGame.catalogEntry(for: game)?.id
        }
    }

    var body: some Scene {
        WindowGroup {
            AliceHubRootView()
                .environment(\.locale, (HubLanguage(rawValue: language) ?? .system).locale)
                .modifier(HubAppearanceModifier())
        }
    }
}

private struct AliceHubRootView: View {
    @AppStorage(OnboardingSettings.completeKey) private var onboardingComplete = false
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var pendingOpenURL: URL?

    private var shouldShowOnboarding: Bool {
        !onboardingComplete && !OnboardingSettings.shouldBypassForLaunchArguments()
    }

    var body: some View {
        Group {
            if shouldShowOnboarding {
                OnboardingView { onlineEnabled in
                    withAnimation(reduceMotion ? nil : .easeInOut(duration: 0.25)) {
                        OnboardingSettings.complete(
                            onlineInstallEnabled: onlineEnabled,
                            onlineInstallKey: OnlineInstall.storageKey
                        )
                        onboardingComplete = true
                    }
                }
            } else {
                LauncherView(pendingOpenURL: $pendingOpenURL)
            }
        }
        .onOpenURL { url in
            if url.isFileURL && ArchiveExtractor.isSupportedArchiveName(url.lastPathComponent) {
                pendingOpenURL = url
            }
        }
    }
}
