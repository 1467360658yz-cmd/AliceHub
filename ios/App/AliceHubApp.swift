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
            guard engine.presentedViewController == nil else { return }
            let host = engine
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
        observers.append(NotificationCenter.default.addObserver(forName: UIWindow.didBecomeKeyNotification, object: nil, queue: .main) { [weak self] note in
            guard let self,
                  ModifierBridge.activeEngine == .system3,
                  let window = note.object as? UIWindow,
                  window.windowLevel > .normal,
                  let root = window.rootViewController else { return }
            self.attachSystem3ModifierButton(to: root)
        })
        return true
    }

    private func attachSystem3ModifierButton(to root: UIViewController) {
        guard let view = root.view, view.viewWithTag(0x4D4F44) == nil else { return }
        let button = UIButton(type: .system)
        button.tag = 0x4D4F44
        button.frame = CGRect(x: 12, y: 60, width: 44, height: 44)
        button.layer.cornerRadius = 22
        button.backgroundColor = UIColor(white: 0, alpha: 0.45)
        button.tintColor = .white
        button.accessibilityLabel = hubText("修改器")
        button.setImage(UIImage(systemName: "wand.and.stars"), for: .normal)
        button.addAction(UIAction { [weak root] _ in
            guard let root else { return }
            NotificationCenter.default.post(name: Notification.Name("AliceHubOpenModifier"), object: root)
        }, for: .touchUpInside)
        let pan = UIPanGestureRecognizer(target: self, action: #selector(dragSystem3ModifierButton(_:)))
        button.addGestureRecognizer(pan)
        view.addSubview(button)
        let clamp: () -> Void = { [weak view] in
            guard let view, let wand = view.viewWithTag(0x4D4F44) else { return }
            let bounds = view.bounds.inset(by: view.safeAreaInsets)
            let halfW = wand.bounds.width / 2
            let halfH = wand.bounds.height / 2
            guard bounds.width > wand.bounds.width, bounds.height > wand.bounds.height else { return }
            wand.center = CGPoint(
                x: min(max(wand.center.x, bounds.minX + halfW), bounds.maxX - halfW),
                y: min(max(wand.center.y, bounds.minY + halfH), bounds.maxY - halfH)
            )
            view.bringSubviewToFront(wand)
        }
        DispatchQueue.main.async(execute: clamp)
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.45, execute: clamp)
    }

    @objc private func dragSystem3ModifierButton(_ pan: UIPanGestureRecognizer) {
        guard let button = pan.view, let superview = button.superview else { return }
        let delta = pan.translation(in: superview)
        let bounds = superview.bounds.inset(by: superview.safeAreaInsets)
        let half = button.bounds.width / 2
        button.center = CGPoint(
            x: min(max(button.center.x + delta.x, bounds.minX + half), bounds.maxX - half),
            y: min(max(button.center.y + delta.y, bounds.minY + half), bounds.maxY - half)
        )
        pan.setTranslation(.zero, in: superview)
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
