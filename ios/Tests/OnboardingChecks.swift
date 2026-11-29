import CoreGraphics
import Foundation

enum OnboardingChecks {
    static func run() {
        checkSettingsPersistence()
        checkFlowTransitions()
        checkWelcomeTimeline()
        print("Onboarding checks passed")
    }

    private static func checkSettingsPersistence() {
        let suite = "io.github.alicehub.test.onboarding.\(UUID().uuidString)"
        guard let defaults = UserDefaults(suiteName: suite) else {
            fatalError("Failed to create isolated UserDefaults suite")
        }
        defer { defaults.removePersistentDomain(forName: suite) }

        precondition(!OnboardingSettings.isComplete(defaults: defaults))
        precondition(OnboardingSettings.shouldPresent(defaults: defaults, arguments: ["AliceHub"]))
        precondition(OnboardingSettings.hasAutoLaunchArgument(["AliceHub", "-autolaunch", "Rance10"]))
        precondition(!OnboardingSettings.hasAutoLaunchArgument(["AliceHub", "-autolaunch"]))
        precondition(!OnboardingSettings.hasAutoLaunchArgument(["AliceHub"]))

        OnboardingSettings.complete(onlineInstallEnabled: true, defaults: defaults)
        precondition(OnboardingSettings.isComplete(defaults: defaults))
        precondition(defaults.bool(forKey: OnboardingSettings.onlineInstallStorageKey))
        precondition(!OnboardingSettings.shouldPresent(defaults: defaults, arguments: ["AliceHub"]))

        OnboardingSettings.complete(onlineInstallEnabled: false, defaults: defaults)
        precondition(OnboardingSettings.isComplete(defaults: defaults))
        precondition(!defaults.bool(forKey: OnboardingSettings.onlineInstallStorageKey))
    }

    private static func checkFlowTransitions() {
        var flow = OnboardingFlowState()
        precondition(flow.step == .welcome)
        precondition(!flow.canGoBack)
        precondition(!flow.goBack())
        precondition(flow.primaryButtonTitleKey == "下一步")

        precondition(flow.handlePrimaryAction() == .advance(to: .saveSync))
        precondition(flow.step == .saveSync)
        precondition(flow.canGoBack)
        precondition(flow.primaryButtonTitleKey == "确定")

        // Without a chosen sync folder, confirming "Use a sync folder" requests the picker.
        precondition(flow.handlePrimaryAction() == .pickSyncFolder)
        precondition(flow.step == .saveSync)

        // While syncing, back and primary actions are disabled.
        flow.beginSync()
        precondition(!flow.canGoBack)
        precondition(flow.handlePrimaryAction() == .none)

        // Failure keeps the user on the save sync page.
        flow.failSync(folderName: nil)
        precondition(flow.canGoBack)
        precondition(flow.step == .saveSync)
        precondition(flow.syncFolderName == nil)

        // Picking a folder inline updates display name without advancing.
        flow.beginSync()
        flow.completeSync(folderName: "AliceHubSaves", advance: false)
        precondition(flow.step == .saveSync)
        precondition(flow.syncFolderName == "AliceHubSaves")

        // Sync notice holds on saveSync until dismissed, then advances cleanly.
        flow.advanceAfterSyncNotice()
        precondition(flow.step == .onlineInstall)
        precondition(flow.goBack())
        precondition(flow.step == .saveSync)

        // Confirming with an already-selected sync folder advances directly.
        precondition(flow.handlePrimaryAction() == .advance(to: .onlineInstall))
        precondition(flow.step == .onlineInstall)
        precondition(flow.primaryButtonTitleKey == "开始使用 AliceHub")

        // Going back and switching to Skip clears the configured sync folder before advancing.
        precondition(flow.goBack())
        precondition(flow.step == .saveSync)
        flow.saveSyncChoice = .skip
        precondition(flow.handlePrimaryAction() == .clearSyncAndAdvance(to: .onlineInstall))
        flow.beginSync()
        flow.completeClearSync()
        precondition(flow.step == .onlineInstall)
        precondition(flow.syncFolderName == nil)

        // Going back again with Skip and no folder advances immediately.
        precondition(flow.goBack())
        precondition(flow.step == .saveSync)
        precondition(flow.handlePrimaryAction() == .advance(to: .onlineInstall))
        precondition(flow.step == .onlineInstall)

        // Online install requires agreeing to the disclaimer before turning on.
        flow.requestOnlineInstall(true)
        precondition(!flow.onlineInstallEnabled)
        precondition(flow.showingOnlineDisclaimer)

        flow.cancelOnlineDisclaimer()
        precondition(!flow.onlineInstallEnabled)
        precondition(!flow.showingOnlineDisclaimer)

        flow.requestOnlineInstall(true)
        precondition(flow.showingOnlineDisclaimer)
        flow.acceptOnlineDisclaimer()
        precondition(flow.onlineInstallEnabled)
        precondition(!flow.showingOnlineDisclaimer)
        precondition(flow.handlePrimaryAction() == .finish(onlineInstallEnabled: true))

        // Turning off online install does not prompt.
        flow.requestOnlineInstall(false)
        precondition(!flow.onlineInstallEnabled)
        precondition(!flow.showingOnlineDisclaimer)
        precondition(flow.handlePrimaryAction() == .finish(onlineInstallEnabled: false))

        // Upgrading users who already enabled online install keep it without re-prompting.
        var existing = OnboardingFlowState(syncFolderName: "iCloud", onlineInstallEnabled: true)
        existing.requestOnlineInstall(true)
        precondition(existing.onlineInstallEnabled)
        precondition(!existing.showingOnlineDisclaimer)

        // Sync notices stay silent for clean uploads and warn on conflicts or skipped files.
        precondition(OnboardingSyncNotice.warning(pushed: 0, conflicts: 0, skipped: 0, language: .chinese) == nil)
        precondition(OnboardingSyncNotice.warning(pushed: 3, conflicts: 0, skipped: 0, language: .chinese) == nil)
        let conflictOnly = OnboardingSyncNotice.warning(pushed: 0, conflicts: 2, skipped: 0, language: .chinese)
        precondition(conflictOnly != nil && conflictOnly!.contains("2"))
        let mixed = OnboardingSyncNotice.warning(pushed: 1, conflicts: 2, skipped: 3, language: .chinese)
        precondition(mixed != nil && mixed!.contains("1") && mixed!.contains("2") && mixed!.contains("3"))
    }

    private static func checkWelcomeTimeline() {
        precondition(OnboardingWelcomeTimeline.phase(0, start: 100, end: 200) == 0.0)
        precondition(OnboardingWelcomeTimeline.phase(150, start: 100, end: 200) == 0.5)
        precondition(OnboardingWelcomeTimeline.phase(300, start: 100, end: 200) == 1.0)

        precondition(OnboardingWelcomeTimeline.decelerate(0.0) == 0.0)
        precondition(OnboardingWelcomeTimeline.decelerate(1.0) == 1.0)
        precondition(OnboardingWelcomeTimeline.decelerate(0.5) == 0.75)

        precondition(abs(OnboardingWelcomeTimeline.overshoot(0.0)) < 1e-9)
        precondition(abs(OnboardingWelcomeTimeline.overshoot(1.0) - 1.0) < 1e-9)
        precondition(OnboardingWelcomeTimeline.overshoot(0.5) > 1.0)

        precondition(abs(OnboardingWelcomeTimeline.settleScale(at: 940.0) - 1.0) < 1e-9)
        precondition(OnboardingWelcomeTimeline.settleScale(at: 1080.0) > 1.0)
        precondition(abs(OnboardingWelcomeTimeline.settleScale(at: 1220.0) - 1.0) < 1e-9)

        precondition(OnboardingWelcomeTimeline.glintPeak(at: 1140.0) == 0.0)
        precondition(abs(OnboardingWelcomeTimeline.glintPeak(at: 1265.0) - 1.0) < 1e-9)
        precondition(OnboardingWelcomeTimeline.glintPeak(at: 1390.0) == 0.0)

        let titleStart = OnboardingWelcomeTimeline.titleReveal(at: 0.0)
        precondition(titleStart.opacity == 0.0 && titleStart.offsetY == 16.0)
        let titleDone = OnboardingWelcomeTimeline.titleReveal(at: OnboardingWelcomeTimeline.durationMs)
        precondition(titleDone.opacity == 1.0 && titleDone.offsetY == 0.0)

        let subtitleStart = OnboardingWelcomeTimeline.subtitleReveal(at: 1200.0)
        precondition(subtitleStart.opacity == 0.0 && subtitleStart.offsetY == 16.0)
        let subtitleDone = OnboardingWelcomeTimeline.subtitleReveal(at: OnboardingWelcomeTimeline.durationMs)
        precondition(subtitleDone.opacity == 1.0 && subtitleDone.offsetY == 0.0)

        // Verify CGImage alpha extraction keeps top-left origin aligned with CGImage.cropping(to:).
        let width = 32
        let height = 32
        var rgba = [UInt8](repeating: 0, count: width * height * 4)
        // Paint only the top-left 16x16 quadrant opaque.
        for row in 0..<16 {
            for col in 0..<16 {
                let offset = (row * width + col) * 4
                rgba[offset] = 255
                rgba[offset + 1] = 255
                rgba[offset + 2] = 255
                rgba[offset + 3] = 255
            }
        }
        guard let context = CGContext(
            data: &rgba,
            width: width,
            height: height,
            bitsPerComponent: 8,
            bytesPerRow: width * 4,
            space: CGColorSpaceCreateDeviceRGB(),
            bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
        ), let cgImage = context.makeImage() else {
            fatalError("Failed to synthesize test CGImage")
        }

        let tiles = OnboardingWelcomeTimeline.generateTiles(from: cgImage, tileSize: 16)
        let repeated = OnboardingWelcomeTimeline.generateTiles(from: cgImage, tileSize: 16)
        precondition(tiles == repeated)
        precondition(tiles.count == 1)
        precondition(tiles[0].x == 0 && tiles[0].y == 0 && tiles[0].width == 16 && tiles[0].height == 16)

        let tile = tiles[0]
        precondition(OnboardingWelcomeTimeline.tileMotion(for: tile, at: tile.startMs, iconSize: 112.0) == nil)
        let settled = OnboardingWelcomeTimeline.tileMotion(
            for: tile,
            at: tile.startMs + OnboardingWelcomeTimeline.tileFlightDurationMs,
            iconSize: 112.0
        )
        precondition(settled == OnboardingWelcomeTimeline.TileMotion(dx: 0.0, dy: 0.0, opacity: 1.0))
    }
}
