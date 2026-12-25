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

extension Notification.Name {
    static let aliceHubTriggerCleanScreenshot = Notification.Name("AliceHubTriggerCleanScreenshot")
    static let aliceHubTriggerQuickSave = Notification.Name("AliceHubTriggerQuickSave")
    static let aliceHubRuntimeOverlayBlockChanged = Notification.Name("AliceHubRuntimeOverlayBlockChanged")
}

final class AppDelegate: NSObject, UIApplicationDelegate {
    private static let modifierButtonTag = 0x4D4F44
    private static let screenshotButtonTag = 0x534352
    private static let screenshotToastTag = 0x534354
    private static let aiSubtitleBannerTag = 0x535542
    private static let defaultScreenshotOverlayX = 0.05
    private static let defaultScreenshotOverlayY = 0.35

    private var observers: [NSObjectProtocol] = []
    private weak var activeGameWindow: UIWindow?
    private weak var activeGameRoot: UIViewController?
    private var screenshotModalOpen = false
    private var screenshotRuntimeBlocked = false
    private var screenshotInFlight = false
    private var quickSaveInFlight = false
    private var screenshotToastWorkItem: DispatchWorkItem?

    func application(_ application: UIApplication, didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]? = nil) -> Bool {
        UITableView.appearance().backgroundColor = UIColor(HubTheme.background)
        UITableViewCell.appearance().backgroundColor = UIColor(HubTheme.surface)
        HubPrivacyWindowController.shared.install()
        ModifierBridge.onCleanScreenshotSaved = { path in
            Self.saveScreenshotToPhotosIfConfigured(path: path)
        }
        let events: [(Notification.Name, () -> Void)] = [
            (UIScene.willDeactivateNotification, { SDL_OnApplicationWillResignActive() }),
            (UIScene.didEnterBackgroundNotification, { SDL_OnApplicationDidEnterBackground() }),
            (UIScene.willEnterForegroundNotification, { SDL_OnApplicationWillEnterForeground() }),
            (UIScene.didActivateNotification, { [weak self] in
                SDL_OnApplicationDidBecomeActive()
                self?.repositionScreenshotButton()
            })
        ]
        observers = events.map { name, callback in
            NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { _ in callback() }
        }
        observers.append(NotificationCenter.default.addObserver(forName: Notification.Name("AliceHubOpenManual"), object: nil, queue: .main) { [weak self] note in
            guard let self,
                  let host = note.object as? UIViewController, host.presentedViewController == nil,
                  let path = note.userInfo?["path"] as? String else { return }
            let game = URL(fileURLWithPath: path).deletingLastPathComponent().deletingLastPathComponent()
            guard let manual = HubToolFiles.manual(in: game) else { return }
            self.activeGameRoot = host
            self.activeGameWindow = host.view.window
            self.screenshotModalOpen = true
            self.syncScreenshotOverlay()
            weak var weakPanel: UIViewController?
            weak var engineWindow = host.view.window
            let restoreEngine = { [weak self] in
                self?.screenshotModalOpen = false
                guard let window = engineWindow else {
                    self?.syncScreenshotOverlay()
                    return
                }
                window.makeKeyAndVisible()
                if #available(iOS 16.0, *) {
                    window.rootViewController?.setNeedsUpdateOfSupportedInterfaceOrientations()
                }
                if let wand = window.rootViewController?.view.viewWithTag(Self.modifierButtonTag) {
                    wand.superview?.bringSubviewToFront(wand)
                }
                self?.syncScreenshotOverlay()
            }
            let panel = LandscapeHostingController(rootView: HubManualView(manual: manual, onDismiss: {
                weakPanel?.dismiss(animated: true, completion: restoreEngine)
            }).environment(\.locale, HubLanguage.current.locale))
            weakPanel = panel
            panel.modalPresentationStyle = .formSheet
            panel.isModalInPresentation = true
            host.present(panel, animated: true)
        })
        observers.append(NotificationCenter.default.addObserver(forName: Notification.Name("AliceHubOpenModifier"), object: nil, queue: .main) { [weak self] note in
            guard let self, let engine = note.object as? UIViewController else { return }
            guard engine.presentedViewController == nil else { return }
            let host = engine
            self.activeGameRoot = engine
            self.activeGameWindow = engine.view.window
            self.screenshotModalOpen = true
            self.syncScreenshotOverlay()
            weak var weakPanel: UIViewController?
            weak var engineWindow = engine.view.window
            let restoreEngine = { [weak self] in
                // Dismissal can hand key/front status back to the launcher window, hiding the engine and wand.
                self?.screenshotModalOpen = false
                guard let window = engineWindow else {
                    self?.syncScreenshotOverlay()
                    return
                }
                window.makeKeyAndVisible()
                if #available(iOS 16.0, *) {
                    window.rootViewController?.setNeedsUpdateOfSupportedInterfaceOrientations()
                }
                if let wand = window.rootViewController?.view.viewWithTag(Self.modifierButtonTag) {
                    wand.superview?.bringSubviewToFront(wand)
                }
                self?.syncScreenshotOverlay()
            }
            let panel = LandscapeHostingController(rootView: ModifierView(dismiss: {
                weakPanel?.dismiss(animated: true, completion: restoreEngine)
            }, dismissForClose: { [weak self] in
                self?.screenshotModalOpen = false
                weakPanel?.dismiss(animated: false)
            }, editScale: { [weak self, weak engine] gameID, scale in
                weakPanel?.dismiss(animated: false) {
                    restoreEngine()
                    guard let engine else { return }
                    self?.screenshotModalOpen = true
                    self?.syncScreenshotOverlay()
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
                  ModifierBridge.activeEngine != nil,
                  let window = note.object as? UIWindow,
                  window.windowLevel > .normal,
                  window.windowLevel < .alert,
                  let root = window.rootViewController else { return }
            self.activeGameWindow = window
            self.activeGameRoot = root
            if ModifierBridge.activeEngine == .system3 {
                self.attachSystem3ModifierButton(to: root)
            }
            self.syncScreenshotOverlay()
        })
        observers.append(NotificationCenter.default.addObserver(forName: .aliceHubScreenshotOverlayChanged, object: nil, queue: .main) { [weak self] _ in
            self?.syncScreenshotOverlay()
        })
        observers.append(NotificationCenter.default.addObserver(forName: .aliceHubRuntimeOverlayBlockChanged, object: nil, queue: .main) { [weak self] note in
            let blocked = (note.userInfo?["blocked"] as? Bool) ?? false
            self?.screenshotRuntimeBlocked = blocked
            self?.syncScreenshotOverlay()
        })
        observers.append(NotificationCenter.default.addObserver(forName: .aliceHubSessionEnded, object: nil, queue: .main) { [weak self] _ in
            guard let self else { return }
            self.screenshotRuntimeBlocked = false
            self.screenshotModalOpen = false
            self.screenshotInFlight = false
            self.quickSaveInFlight = false
            self.screenshotToastWorkItem?.cancel()
            self.screenshotToastWorkItem = nil
            self.activeGameRoot?.view.viewWithTag(Self.screenshotButtonTag)?.removeFromSuperview()
            self.activeGameRoot?.view.viewWithTag(Self.aiSubtitleBannerTag)?.removeFromSuperview()
            self.activeGameWindow?.viewWithTag(Self.screenshotToastTag)?.removeFromSuperview()
            self.activeGameRoot?.view.viewWithTag(Self.screenshotToastTag)?.removeFromSuperview()
            self.activeGameRoot = nil
            self.activeGameWindow = nil
        })
        observers.append(NotificationCenter.default.addObserver(forName: .aliceHubAiSubtitleUpdated, object: nil, queue: .main) { [weak self] note in
            let text = (note.userInfo?["translated"] as? String) ?? ""
            self?.updateAiSubtitleBanner(text: text)
        })
        observers.append(NotificationCenter.default.addObserver(forName: .aliceHubAiTranslateConfigChanged, object: nil, queue: .main) { [weak self] _ in
            let cfg = AiTranslateConfig.load()
            if !cfg.enabled || cfg.isInjectMode {
                self?.updateAiSubtitleBanner(text: "")
            } else {
                self?.updateAiSubtitleBanner(text: AiTranslateSessionBridge.shared.currentSubtitle)
            }
        })
        observers.append(NotificationCenter.default.addObserver(forName: .aliceHubTriggerCleanScreenshot, object: nil, queue: .main) { [weak self] note in
            let engine = (note.userInfo?["engine"] as? String).flatMap(ModifierEngine.init(rawValue:))
            let title = note.userInfo?["gameTitle"] as? String
            let host = note.object as? UIViewController
            self?.triggerCleanScreenshot(explicitEngine: engine, explicitTitle: title, host: host)
        })
        observers.append(NotificationCenter.default.addObserver(forName: .aliceHubTriggerQuickSave, object: nil, queue: .main) { [weak self] note in
            let engine = (note.userInfo?["engine"] as? String).flatMap(ModifierEngine.init(rawValue:))
            let isLoad = (note.userInfo?["isLoad"] as? Bool) ?? false
            let slot = (note.userInfo?["slot"] as? Int) ?? 1
            let host = note.object as? UIViewController
            self?.triggerQuickSaveShortcut(explicitEngine: engine, isLoad: isLoad, slot: slot, host: host)
        })
        observers.append(NotificationCenter.default.addObserver(forName: UIDevice.orientationDidChangeNotification, object: nil, queue: .main) { [weak self] _ in
            DispatchQueue.main.async { self?.repositionScreenshotButton() }
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) { self?.repositionScreenshotButton() }
        })
        return true
    }

    private func attachSystem3ModifierButton(to root: UIViewController) {
        guard let view = root.view, view.viewWithTag(Self.modifierButtonTag) == nil else { return }
        let button = UIButton(type: .system)
        button.tag = Self.modifierButtonTag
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
            guard let view, let wand = view.viewWithTag(Self.modifierButtonTag) else { return }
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

    private func updateAiSubtitleBanner(text: String) {
        guard let container = activeGameRoot?.view else { return }
        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
        let cfg = AiTranslateConfig.load()
        guard !trimmed.isEmpty, cfg.enabled, !cfg.isInjectMode, ModifierBridge.activeEngine != nil else {
            container.viewWithTag(Self.aiSubtitleBannerTag)?.removeFromSuperview()
            return
        }
        let banner: UIView
        let label: UILabel
        if let existing = container.viewWithTag(Self.aiSubtitleBannerTag),
           let existingLabel = existing.subviews.first as? UILabel {
            banner = existing
            label = existingLabel
        } else {
            let created = UIView()
            created.tag = Self.aiSubtitleBannerTag
            created.translatesAutoresizingMaskIntoConstraints = false
            created.isUserInteractionEnabled = false
            created.layer.cornerRadius = 10
            let lbl = UILabel()
            lbl.translatesAutoresizingMaskIntoConstraints = false
            lbl.numberOfLines = 4
            lbl.textAlignment = .center
            lbl.font = .systemFont(ofSize: 15, weight: .semibold)
            lbl.textColor = .white
            lbl.shadowColor = UIColor.black.withAlphaComponent(0.9)
            lbl.shadowOffset = CGSize(width: 0, height: 1)
            created.addSubview(lbl)
            container.addSubview(created)
            NSLayoutConstraint.activate([
                lbl.topAnchor.constraint(equalTo: created.topAnchor, constant: 8),
                lbl.bottomAnchor.constraint(equalTo: created.bottomAnchor, constant: -8),
                lbl.leadingAnchor.constraint(equalTo: created.leadingAnchor, constant: 14),
                lbl.trailingAnchor.constraint(equalTo: created.trailingAnchor, constant: -14),
                created.centerXAnchor.constraint(equalTo: container.safeAreaLayoutGuide.centerXAnchor),
                created.bottomAnchor.constraint(equalTo: container.safeAreaLayoutGuide.bottomAnchor, constant: -14),
                created.widthAnchor.constraint(lessThanOrEqualTo: container.safeAreaLayoutGuide.widthAnchor, multiplier: 0.88),
            ])
            banner = created
            label = lbl
        }
        banner.backgroundColor = cfg.transparentSubtitles
            ? UIColor.black.withAlphaComponent(0.18)
            : UIColor.black.withAlphaComponent(0.72)
        banner.isHidden = screenshotModalOpen || activeGameRoot?.presentedViewController != nil
        label.text = trimmed
        container.bringSubviewToFront(banner)
    }

    private func syncScreenshotOverlay() {
        guard let root = activeGameRoot, let view = root.view else { return }
        let enabled = ModifierBridge.activeEngine != nil && ModifierBridge.isScreenshotOverlayEnabled()
        if !enabled {
            view.viewWithTag(Self.screenshotButtonTag)?.removeFromSuperview()
            return
        }
        let button: UIButton
        if let existing = view.viewWithTag(Self.screenshotButtonTag) as? UIButton {
            button = existing
        } else {
            let created = UIButton(type: .system)
            created.tag = Self.screenshotButtonTag
            created.frame = CGRect(x: 12, y: 116, width: 44, height: 44)
            created.layer.cornerRadius = 22
            created.backgroundColor = UIColor(white: 0.08, alpha: 0.56)
            created.tintColor = .white
            created.layer.borderWidth = 1.0
            created.layer.borderColor = UIColor.white.withAlphaComponent(0.28).cgColor
            created.layer.shadowColor = UIColor.black.cgColor
            created.layer.shadowOpacity = 0.35
            created.layer.shadowRadius = 4
            created.layer.shadowOffset = CGSize(width: 0, height: 2)
            created.accessibilityLabel = hubText("一键纯净截图")
            let symbolConfig = UIImage.SymbolConfiguration(pointSize: 17, weight: .semibold)
            created.setImage(UIImage(systemName: "camera.fill", withConfiguration: symbolConfig), for: .normal)
            created.addAction(UIAction { [weak self] _ in
                self?.triggerCleanScreenshot()
            }, for: .touchUpInside)
            let pan = UIPanGestureRecognizer(target: self, action: #selector(dragScreenshotButton(_:)))
            created.addGestureRecognizer(pan)
            view.addSubview(created)
            button = created
            DispatchQueue.main.async { [weak self] in self?.repositionScreenshotButton() }
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.45) { [weak self] in self?.repositionScreenshotButton() }
        }
        let shouldHide = screenshotModalOpen || screenshotRuntimeBlocked || root.presentedViewController != nil
        button.isHidden = shouldHide
        if !shouldHide {
            repositionScreenshotButton()
            view.bringSubviewToFront(button)
        }
    }

    private func repositionScreenshotButton() {
        guard let view = activeGameRoot?.view,
              let button = view.viewWithTag(Self.screenshotButtonTag) else { return }
        let safeBounds = view.bounds.inset(by: view.safeAreaInsets)
        let halfW = button.bounds.width / 2
        let halfH = button.bounds.height / 2
        guard safeBounds.width > button.bounds.width, safeBounds.height > button.bounds.height else { return }
        let minX = safeBounds.minX + halfW
        let maxX = safeBounds.maxX - halfW
        let minY = safeBounds.minY + halfH
        let maxY = safeBounds.maxY - halfH
        let saved = ModifierBridge.screenshotOverlayPosition()
        let normX = saved?.x ?? Self.defaultScreenshotOverlayX
        let normY = saved?.y ?? Self.defaultScreenshotOverlayY
        button.center = CGPoint(
            x: minX + CGFloat(normX) * max(0, maxX - minX),
            y: minY + CGFloat(normY) * max(0, maxY - minY)
        )
        if !button.isHidden {
            view.bringSubviewToFront(button)
        }
    }

    @objc private func dragScreenshotButton(_ pan: UIPanGestureRecognizer) {
        guard let button = pan.view, let superview = button.superview else { return }
        let delta = pan.translation(in: superview)
        let safeBounds = superview.bounds.inset(by: superview.safeAreaInsets)
        let halfW = button.bounds.width / 2
        let halfH = button.bounds.height / 2
        let minX = safeBounds.minX + halfW
        let maxX = max(minX, safeBounds.maxX - halfW)
        let minY = safeBounds.minY + halfH
        let maxY = max(minY, safeBounds.maxY - halfH)
        button.center = CGPoint(
            x: min(max(button.center.x + delta.x, minX), maxX),
            y: min(max(button.center.y + delta.y, minY), maxY)
        )
        pan.setTranslation(.zero, in: superview)
        if pan.state == .ended || pan.state == .cancelled {
            let spanX = max(1, maxX - minX)
            let spanY = max(1, maxY - minY)
            let normX = min(max(Double((button.center.x - minX) / spanX), 0.0), 1.0)
            let normY = min(max(Double((button.center.y - minY) / spanY), 0.0), 1.0)
            ModifierBridge.saveScreenshotOverlayPosition(x: normX, y: normY)
        }
    }

    private func triggerCleanScreenshot(explicitEngine: ModifierEngine? = nil, explicitTitle: String? = nil, host: UIViewController? = nil) {
        guard !screenshotInFlight else { return }
        guard let engine = explicitEngine ?? ModifierBridge.activeEngine else { return }
        let title: String
        if let explicitTitle, !explicitTitle.isEmpty {
            title = explicitTitle
        } else if let activeID = ModifierBridge.activeGameID, !activeID.isEmpty {
            title = URL(fileURLWithPath: activeID).lastPathComponent
        } else if let name = ModifierBridge.currentGame()?.name, !name.isEmpty {
            title = name
        } else {
            title = "Game"
        }
        let targetHost = host ?? activeGameRoot
        screenshotInFlight = true
        if let button = activeGameRoot?.view.viewWithTag(Self.screenshotButtonTag) {
            button.alpha = 0.55
        }
        Task { @MainActor [weak self, weak targetHost] in
            let result = await ModifierBridge.captureCleanScreenshotAsync(engine: engine, gameTitle: title)
            guard let self else { return }
            self.screenshotInFlight = false
            if let button = self.activeGameRoot?.view.viewWithTag(Self.screenshotButtonTag) {
                button.alpha = 1.0
            }
            guard let feedbackView = targetHost?.view.window ?? self.activeGameWindow ?? self.activeGameRoot?.view else { return }
            if result.ok {
                let impact = UIImpactFeedbackGenerator(style: .light)
                impact.impactOccurred()
                self.showShutterFlash(in: feedbackView)
                let fileName = result.fileName ?? ""
                let toastText = fileName.isEmpty
                    ? hubText("纯净截图已保存")
                    : "\(hubText("纯净截图已保存"))\n\(fileName)"
                self.showScreenshotToast(in: feedbackView, text: toastText, isError: false)
            } else {
                let reason: String
                switch result.error {
                case "timeout": reason = hubText("游戏正忙，请稍后重试")
                case "busy": reason = hubText("操作进行中，请稍候")
                case "vm_stopped": reason = hubText("游戏已退出")
                case "no_dir", "mkdir_failed": reason = hubText("无法创建截图目录")
                default: reason = hubText("纯净截图失败")
                }
                self.showScreenshotToast(in: feedbackView, text: reason, isError: true)
            }
        }
    }

    private func triggerQuickSaveShortcut(
        explicitEngine: ModifierEngine? = nil,
        isLoad: Bool,
        slot: Int = 1,
        host: UIViewController? = nil
    ) {
        guard !quickSaveInFlight else { return }
        guard let engine = explicitEngine ?? ModifierBridge.activeEngine else { return }
        let targetHost = host ?? activeGameRoot
        let resolvedSlot = max(1, slot)
        if engine != .system4 {
            if let feedbackView = targetHost?.view.window ?? activeGameWindow ?? activeGameRoot?.view {
                showScreenshotToast(in: feedbackView, text: hubText("当前引擎暂不支持即时存档"), isError: true)
            }
            return
        }
        quickSaveInFlight = true
        Task { @MainActor [weak self, weak targetHost] in
            let result = isLoad
                ? await ModifierBridge.quickLoad(slot: resolvedSlot)
                : await ModifierBridge.quickSave(slot: resolvedSlot)
            guard let self else { return }
            self.quickSaveInFlight = false
            guard let feedbackView = targetHost?.view.window ?? self.activeGameWindow ?? self.activeGameRoot?.view else { return }
            if result.ok {
                let impact = UIImpactFeedbackGenerator(style: .light)
                impact.impactOccurred()
                let msg = isLoad
                    ? hubText("已读取即时存档 (槽位 %lld)", resolvedSlot)
                    : hubText("已即时存档 (槽位 %lld)", resolvedSlot)
                self.showScreenshotToast(in: feedbackView, text: msg, isError: false)
            } else {
                let reason: String
                switch result.error {
                case "slot_empty": reason = hubText("槽位 %lld 为空", resolvedSlot)
                case "movie_playing": reason = hubText("视频播放期间无法即时存档")
                case "ain_mismatch": reason = hubText("该存档与当前游戏版本不匹配")
                case "timeout": reason = hubText("游戏正忙，请稍后重试")
                case "busy": reason = hubText("操作进行中，请稍候")
                case "unsupported": reason = hubText("当前引擎暂不支持即时存档")
                case "vm_stopped": reason = hubText("游戏已退出")
                default: reason = isLoad ? hubText("即时读档失败") : hubText("即时存档失败")
                }
                self.showScreenshotToast(in: feedbackView, text: reason, isError: true)
            }
        }
    }

    private func showShutterFlash(in container: UIView) {
        let flash = UIView(frame: container.bounds)
        flash.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        flash.backgroundColor = .white
        flash.alpha = 0.42
        flash.isUserInteractionEnabled = false
        container.addSubview(flash)
        UIView.animate(withDuration: 0.18, delay: 0, options: [.curveEaseOut, .allowUserInteraction]) {
            flash.alpha = 0.0
        } completion: { _ in
            flash.removeFromSuperview()
        }
    }

    private func showScreenshotToast(in container: UIView, text: String, isError: Bool) {
        screenshotToastWorkItem?.cancel()
        container.viewWithTag(Self.screenshotToastTag)?.removeFromSuperview()

        let pill = UIView()
        pill.tag = Self.screenshotToastTag
        pill.isUserInteractionEnabled = false
        pill.backgroundColor = isError ? UIColor.systemRed.withAlphaComponent(0.86) : UIColor(white: 0.08, alpha: 0.82)
        pill.layer.cornerRadius = 14
        pill.layer.borderWidth = 0.5
        pill.layer.borderColor = UIColor.white.withAlphaComponent(0.22).cgColor
        pill.translatesAutoresizingMaskIntoConstraints = false
        pill.alpha = 0.0

        let iconName = isError ? "exclamationmark.triangle.fill" : "checkmark.circle.fill"
        let icon = UIImageView(image: UIImage(systemName: iconName))
        icon.tintColor = isError ? .white : .systemGreen
        icon.contentMode = .scaleAspectFit
        icon.translatesAutoresizingMaskIntoConstraints = false

        let label = UILabel()
        label.text = text
        label.textColor = .white
        label.font = .systemFont(ofSize: 13, weight: .semibold)
        label.numberOfLines = 2
        label.lineBreakMode = .byTruncatingMiddle
        label.translatesAutoresizingMaskIntoConstraints = false

        let stack = UIStackView(arrangedSubviews: [icon, label])
        stack.axis = .horizontal
        stack.alignment = .center
        stack.spacing = 8
        stack.translatesAutoresizingMaskIntoConstraints = false

        pill.addSubview(stack)
        container.addSubview(pill)
        NSLayoutConstraint.activate([
            icon.widthAnchor.constraint(equalToConstant: 18),
            icon.heightAnchor.constraint(equalToConstant: 18),
            stack.topAnchor.constraint(equalTo: pill.topAnchor, constant: 9),
            stack.bottomAnchor.constraint(equalTo: pill.bottomAnchor, constant: -9),
            stack.leadingAnchor.constraint(equalTo: pill.leadingAnchor, constant: 14),
            stack.trailingAnchor.constraint(equalTo: pill.trailingAnchor, constant: -14),
            pill.centerXAnchor.constraint(equalTo: container.safeAreaLayoutGuide.centerXAnchor),
            pill.bottomAnchor.constraint(equalTo: container.safeAreaLayoutGuide.bottomAnchor, constant: -20),
            pill.widthAnchor.constraint(lessThanOrEqualTo: container.safeAreaLayoutGuide.widthAnchor, multiplier: 0.8),
        ])

        UIView.animate(withDuration: 0.15, delay: 0, options: [.curveEaseOut, .allowUserInteraction]) {
            pill.alpha = 1.0
        }

        let dismiss = DispatchWorkItem { [weak pill] in
            guard let pill else { return }
            UIView.animate(withDuration: 0.25, delay: 0, options: [.curveEaseIn, .allowUserInteraction]) {
                pill.alpha = 0.0
            } completion: { _ in
                pill.removeFromSuperview()
            }
        }
        screenshotToastWorkItem = dismiss
        DispatchQueue.main.asyncAfter(deadline: .now() + (isError ? 2.2 : 2.0), execute: dismiss)
    }

    private static func saveScreenshotToPhotosIfConfigured(path: String) {
        guard Bundle.main.object(forInfoDictionaryKey: "NSPhotoLibraryAddUsageDescription") != nil else { return }
        DispatchQueue.global(qos: .utility).async {
            guard let image = UIImage(contentsOfFile: path) else { return }
            DispatchQueue.main.async {
                UIImageWriteToSavedPhotosAlbum(image, nil, nil, nil)
            }
        }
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
    @ObservedObject private var privacyStore = HubPrivacyStore.shared
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var pendingOpenURL: URL?

    private var shouldShowOnboarding: Bool {
        !onboardingComplete && !OnboardingSettings.shouldBypassForLaunchArguments()
    }

    var body: some View {
        HubSecureRootContainer(isSecure: privacyStore.secureScreenEnabled) {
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
        .ignoresSafeArea()
    }
}
