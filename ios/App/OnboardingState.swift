import CoreGraphics
import Foundation

enum OnboardingSettings {
    static let completeKey = "hub.onboardingComplete"
    static let onlineInstallStorageKey = "hub.onlineInstall"

    static func isComplete(defaults: UserDefaults = .standard) -> Bool {
        defaults.bool(forKey: completeKey)
    }

    static func hasAutoLaunchArgument(_ arguments: [String] = ProcessInfo.processInfo.arguments) -> Bool {
        guard let index = arguments.firstIndex(of: "-autolaunch") else { return false }
        return index + 1 < arguments.count
    }

    static func shouldBypassForLaunchArguments(_ arguments: [String] = ProcessInfo.processInfo.arguments) -> Bool {
#if DEBUG
        return hasAutoLaunchArgument(arguments)
#else
        return false
#endif
    }

    static func shouldPresent(
        defaults: UserDefaults = .standard,
        arguments: [String] = ProcessInfo.processInfo.arguments
    ) -> Bool {
        !isComplete(defaults: defaults) && !shouldBypassForLaunchArguments(arguments)
    }

    static func complete(
        onlineInstallEnabled: Bool,
        defaults: UserDefaults = .standard,
        onlineInstallKey: String = onlineInstallStorageKey
    ) {
        defaults.set(onlineInstallEnabled, forKey: onlineInstallKey)
        defaults.set(true, forKey: completeKey)
    }
}

enum OnboardingStep: Int, CaseIterable, Equatable {
    case welcome = 0
    case saveSync = 1
    case onlineInstall = 2

    static var totalCount: Int { allCases.count }

    var stepNumber: Int { rawValue + 1 }

    var progress: Double { Double(stepNumber) / Double(Self.totalCount) }

    var canGoBack: Bool { rawValue > 0 }

    var previous: OnboardingStep? { OnboardingStep(rawValue: rawValue - 1) }

    var next: OnboardingStep? { OnboardingStep(rawValue: rawValue + 1) }
}

enum OnboardingSaveSyncChoice: Equatable {
    case syncFolder
    case skip
}

enum OnboardingPrimaryAction: Equatable {
    case none
    case advance(to: OnboardingStep)
    case pickSyncFolder
    case clearSyncAndAdvance(to: OnboardingStep)
    case finish(onlineInstallEnabled: Bool)
}

struct OnboardingFlowState: Equatable {
    var step: OnboardingStep = .welcome
    var saveSyncChoice: OnboardingSaveSyncChoice = .syncFolder
    var syncFolderName: String?
    var onlineInstallEnabled: Bool
    var showingOnlineDisclaimer = false
    var isSyncing = false

    init(syncFolderName: String? = nil, onlineInstallEnabled: Bool = false) {
        self.syncFolderName = syncFolderName
        self.onlineInstallEnabled = onlineInstallEnabled
    }

    var canGoBack: Bool { step.canGoBack && !isSyncing }

    var primaryButtonTitleKey: String {
        switch step {
        case .welcome:
            return "下一步"
        case .saveSync:
            return "确定"
        case .onlineInstall:
            return "开始使用 AliceHub"
        }
    }

    mutating func goBack() -> Bool {
        guard canGoBack, let previous = step.previous else { return false }
        step = previous
        return true
    }

    mutating func handlePrimaryAction() -> OnboardingPrimaryAction {
        guard !isSyncing else { return .none }
        switch step {
        case .welcome:
            step = .saveSync
            return .advance(to: .saveSync)
        case .saveSync:
            switch saveSyncChoice {
            case .syncFolder:
                if syncFolderName != nil {
                    step = .onlineInstall
                    return .advance(to: .onlineInstall)
                }
                return .pickSyncFolder
            case .skip:
                if syncFolderName != nil {
                    return .clearSyncAndAdvance(to: .onlineInstall)
                }
                step = .onlineInstall
                return .advance(to: .onlineInstall)
            }
        case .onlineInstall:
            return .finish(onlineInstallEnabled: onlineInstallEnabled)
        }
    }

    mutating func beginSync() {
        isSyncing = true
    }

    mutating func completeSync(folderName: String?, advance: Bool) {
        isSyncing = false
        syncFolderName = folderName
        saveSyncChoice = .syncFolder
        if advance {
            step = .onlineInstall
        }
    }

    mutating func failSync(folderName: String?) {
        isSyncing = false
        syncFolderName = folderName
    }

    mutating func completeClearSync() {
        isSyncing = false
        syncFolderName = nil
        step = .onlineInstall
    }

    mutating func advanceAfterSyncNotice() {
        guard step == .saveSync && !isSyncing else { return }
        step = .onlineInstall
    }

    mutating func requestOnlineInstall(_ enabled: Bool) {
        if !enabled {
            onlineInstallEnabled = false
            showingOnlineDisclaimer = false
        } else if !onlineInstallEnabled {
            showingOnlineDisclaimer = true
        }
    }

    mutating func acceptOnlineDisclaimer() {
        onlineInstallEnabled = true
        showingOnlineDisclaimer = false
    }

    mutating func cancelOnlineDisclaimer() {
        onlineInstallEnabled = false
        showingOnlineDisclaimer = false
    }
}

enum OnboardingSyncNotice {
    /// Returns a localized warning message when an initial save upload encounters
    /// conflicting or skipped files, or `nil` when everything synced cleanly.
    static func warning(
        pushed: Int,
        conflicts: Int,
        skipped: Int,
        language: HubLanguage = .current,
        bundle: Bundle = .main
    ) -> String? {
        guard conflicts > 0 || skipped > 0 else { return nil }
        var lines: [String] = []
        if pushed > 0 {
            lines.append(language.text("同步完成：上传 %lld 个文件。", arguments: [pushed], bundle: bundle))
        }
        if conflicts > 0 {
            lines.append(language.text("%lld 个文件两边都有不同修改，已保持不变。", arguments: [conflicts], bundle: bundle))
        }
        if skipped > 0 {
            lines.append(language.text("%lld 个文件正在修改，已跳过。", arguments: [skipped], bundle: bundle))
        }
        return lines.joined(separator: "\n")
    }
}

enum OnboardingWelcomeTimeline {
    static let durationMs: Double = 1750.0
    static let tileSettleStartMs: Double = 940.0
    static let tileSettleEndMs: Double = 1220.0
    static let tileSettleFadeEndMs: Double = 990.0
    static let tileFlightDurationMs: Double = 450.0
    static let glintStartMs: Double = 1140.0
    static let glintEndMs: Double = 1390.0
    static let titleRevealStartMs: Double = 1110.0
    static let titleRevealEndMs: Double = 1510.0
    static let subtitleRevealStartMs: Double = 1300.0
    static let subtitleRevealEndMs: Double = 1750.0
    static let defaultTileSize = 16
    static let iconBoxRatio: Double = 112.0 / 170.0

    struct TileSpec: Equatable {
        let x: Int
        let y: Int
        let width: Int
        let height: Int
        let startMs: Double
        let offsetX: Int
        let offsetY: Int

        var rect: CGRect {
            CGRect(x: x, y: y, width: width, height: height)
        }
    }

    struct TileMotion: Equatable {
        let dx: Double
        let dy: Double
        let opacity: Double
    }

    struct RevealState: Equatable {
        let opacity: Double
        let offsetY: Double
    }

    private struct SeededRandom {
        private var state: UInt64

        init(seed: UInt64) {
            self.state = seed
        }

        mutating func nextUInt64() -> UInt64 {
            state &+= 0x9E3779B97F4A7C15
            var z = state
            z = (z ^ (z >> 30)) &* 0xBF58476D1CE4E5B9
            z = (z ^ (z >> 27)) &* 0x94D049BB133111EB
            return z ^ (z >> 31)
        }

        mutating func nextInt(upperBound: Int) -> Int {
            guard upperBound > 1 else { return 0 }
            return Int(nextUInt64() % UInt64(upperBound))
        }

        mutating func nextInt(in range: ClosedRange<Int>) -> Int {
            let span = range.upperBound - range.lowerBound + 1
            return range.lowerBound + nextInt(upperBound: span)
        }
    }

    static func phase(_ time: Double, start: Double, end: Double) -> Double {
        guard end > start else { return time >= end ? 1.0 : 0.0 }
        return min(max((time - start) / (end - start), 0.0), 1.0)
    }

    static func decelerate(_ t: Double) -> Double {
        let clamped = min(max(t, 0.0), 1.0)
        let remaining = 1.0 - clamped
        return 1.0 - remaining * remaining
    }

    static func overshoot(_ t: Double, tension: Double = 2.0) -> Double {
        let x = min(max(t, 0.0), 1.0) - 1.0
        return x * x * ((tension + 1.0) * x + tension) + 1.0
    }

    static func settleScale(at time: Double) -> Double {
        let settle = overshoot(phase(time, start: tileSettleStartMs, end: tileSettleEndMs), tension: 2.0)
        return 1.0 + 0.14 * (settle - 1.0) * phase(time, start: tileSettleStartMs, end: tileSettleFadeEndMs)
    }

    static func glintPeak(at time: Double) -> Double {
        let glint = phase(time, start: glintStartMs, end: glintEndMs)
        guard glint > 0.0 && glint < 1.0 else { return 0.0 }
        return 1.0 - abs(2.0 * glint - 1.0)
    }

    static func titleReveal(at time: Double, maxOffset: Double = 16.0) -> RevealState {
        let fraction = decelerate(phase(time, start: titleRevealStartMs, end: titleRevealEndMs))
        return RevealState(opacity: fraction, offsetY: maxOffset * (1.0 - fraction))
    }

    static func subtitleReveal(at time: Double, maxOffset: Double = 16.0) -> RevealState {
        let fraction = decelerate(phase(time, start: subtitleRevealStartMs, end: subtitleRevealEndMs))
        return RevealState(opacity: fraction, offsetY: maxOffset * (1.0 - fraction))
    }

    static func tileMotion(for tile: TileSpec, at time: Double, iconSize: Double) -> TileMotion? {
        let progress = phase(time, start: tile.startMs, end: tile.startMs + tileFlightDurationMs)
        guard progress > 0.0 else { return nil }
        let remaining = 1.0 - progress
        let factor = iconSize / 112.0 * remaining * remaining
        return TileMotion(
            dx: (Double(tile.offsetX) * factor).rounded(),
            dy: (Double(tile.offsetY) * factor).rounded(),
            opacity: 1.0 - remaining * remaining
        )
    }

    static func generateTiles(
        width: Int,
        height: Int,
        tileSize: Int? = nil,
        alphaAt: (Int, Int) -> UInt8
    ) -> [TileSpec] {
        guard width > 0, height > 0 else { return [] }
        let step = max(1, tileSize ?? max(defaultTileSize, min(width, height) / 16))
        var rng = SeededRandom(seed: 42)
        var tiles: [TileSpec] = []
        var y = 0
        while y < height {
            let bottom = min(y + step, height)
            var x = 0
            while x < width {
                let right = min(x + step, width)
                var hasOpaquePixel = false
                rowLoop: for row in y..<bottom {
                    for col in x..<right {
                        if alphaAt(col, row) != 0 {
                            hasOpaquePixel = true
                            break rowLoop
                        }
                    }
                }
                if hasOpaquePixel {
                    let start = 360.0 * Double(x + y) / Double(width + height) + Double(rng.nextInt(upperBound: 125))
                    let offsetX = rng.nextInt(in: -20...20)
                    let offsetY = rng.nextInt(in: -20...20)
                    tiles.append(TileSpec(
                        x: x, y: y, width: right - x, height: bottom - y,
                        startMs: start, offsetX: offsetX, offsetY: offsetY
                    ))
                }
                x += step
            }
            y += step
        }
        return tiles
    }

    static func generateTiles(from cgImage: CGImage, tileSize: Int? = nil) -> [TileSpec] {
        let width = cgImage.width
        let height = cgImage.height
        guard width > 0, height > 0 else { return [] }
        let bytesPerRow = width * 4
        var pixels = [UInt8](repeating: 0, count: height * bytesPerRow)
        guard let context = CGContext(
            data: &pixels,
            width: width,
            height: height,
            bitsPerComponent: 8,
            bytesPerRow: bytesPerRow,
            space: CGColorSpaceCreateDeviceRGB(),
            bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
        ) else { return [] }
        context.draw(cgImage, in: CGRect(x: 0, y: 0, width: width, height: height))
        return generateTiles(width: width, height: height, tileSize: tileSize) { col, row in
            pixels[(row * width + col) * 4 + 3]
        }
    }
}
