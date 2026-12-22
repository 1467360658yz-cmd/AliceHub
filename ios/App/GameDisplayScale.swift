import Foundation
import CryptoKit

enum GameDisplayScale: String, CaseIterable, Identifiable {
    case font, scrollbar

    static let defaultPercent = 100

    var id: Self { self }
    var range: ClosedRange<Int> { self == .font ? 75...160 : 100...300 }
    var step: Int { self == .font ? 5 : 10 }
    var presets: [Int] { self == .font ? [80, 90, 100, 115, 130, 150] : [100, 130, 160, 200, 250, 300] }

    func clamped(_ percent: Int) -> Int {
        min(max(percent, range.lowerBound), range.upperBound)
    }

    func percent(for game: String, defaults: UserDefaults = .standard) -> Int {
        clamped(defaults.object(forKey: key(for: game)) as? Int ?? Self.defaultPercent)
    }

    func save(_ percent: Int, for game: String, defaults: UserDefaults = .standard) {
        let value = clamped(percent)
        if value == Self.defaultPercent {
            defaults.removeObject(forKey: key(for: game))
        } else {
            defaults.set(value, forKey: key(for: game))
        }
    }

    private func key(for game: String) -> String {
        "hub.displayScale.\(rawValue).\(game)"
    }
}

struct FontAdjustmentConfig: Codable, Equatable, Sendable {
    static let defaultFontSizePercent = 100
    static let minFontSizePercent = 75
    static let maxFontSizePercent = 160
    static let defaultSpacingPercent = 100
    static let minSpacingPercent = 50
    static let maxSpacingPercent = 200

    var fontSizePercent: Int = defaultFontSizePercent
    var letterSpacingPercent: Int = defaultSpacingPercent
    var lineSpacingPercent: Int = defaultSpacingPercent
    var overflowGuard: Bool = true

    static let standard = FontAdjustmentConfig()

    var isDefault: Bool {
        fontSizePercent == Self.defaultFontSizePercent &&
        letterSpacingPercent == Self.defaultSpacingPercent &&
        lineSpacingPercent == Self.defaultSpacingPercent &&
        overflowGuard
    }

    func normalized() -> FontAdjustmentConfig {
        FontAdjustmentConfig(
            fontSizePercent: min(max(fontSizePercent, Self.minFontSizePercent), Self.maxFontSizePercent),
            letterSpacingPercent: min(max(letterSpacingPercent, Self.minSpacingPercent), Self.maxSpacingPercent),
            lineSpacingPercent: min(max(lineSpacingPercent, Self.minSpacingPercent), Self.maxSpacingPercent),
            overflowGuard: overflowGuard
        )
    }

    func environmentVariables(prefix: String) -> [String: String] {
        let n = normalized()
        var env: [String: String] = [:]
        if n.fontSizePercent != Self.defaultFontSizePercent {
            env["\(prefix)_FONT_SCALE"] = String(n.fontSizePercent)
        }
        if n.letterSpacingPercent != Self.defaultSpacingPercent {
            env["\(prefix)_LETTER_SPACING"] = String(n.letterSpacingPercent)
        }
        if n.lineSpacingPercent != Self.defaultSpacingPercent {
            env["\(prefix)_LINE_SPACING"] = String(n.lineSpacingPercent)
        }
        if !n.overflowGuard {
            env["\(prefix)_OVERFLOW_GUARD"] = "0"
        }
        return env
    }

    static func allEnvironmentKeys(prefix: String) -> [String] {
        [
            "\(prefix)_FONT_SCALE",
            "\(prefix)_LETTER_SPACING",
            "\(prefix)_LINE_SPACING",
            "\(prefix)_OVERFLOW_GUARD",
        ]
    }
}

enum FontAdjustmentStore {
    private static let keyPrefix = "hub.fontAdj."

    private static func storageKey(gameID: String, fontID: String) -> String {
        let cleanFont = fontID.trimmingCharacters(in: .whitespacesAndNewlines)
        return "\(keyPrefix)\(gameID).\(cleanFont.isEmpty ? "default" : cleanFont)"
    }

    static func load(for gameID: String, fontID: String = "default", defaults: UserDefaults = .standard) -> FontAdjustmentConfig {
        guard !gameID.isEmpty else { return .standard }
        if let data = defaults.data(forKey: storageKey(gameID: gameID, fontID: fontID)),
           let decoded = try? JSONDecoder().decode(FontAdjustmentConfig.self, from: data) {
            return decoded.normalized()
        }
        let legacyFont = GameDisplayScale.font.percent(for: gameID, defaults: defaults)
        return FontAdjustmentConfig(fontSizePercent: legacyFont).normalized()
    }

    static func save(_ config: FontAdjustmentConfig, for gameID: String, fontID: String = "default", defaults: UserDefaults = .standard) {
        guard !gameID.isEmpty else { return }
        let normalized = config.normalized()
        let key = storageKey(gameID: gameID, fontID: fontID)
        if normalized.isDefault {
            defaults.removeObject(forKey: key)
        } else if let data = try? JSONEncoder().encode(normalized) {
            defaults.set(data, forKey: key)
        }
        GameDisplayScale.font.save(normalized.fontSizePercent, for: gameID, defaults: defaults)
    }
}

enum ModifierMenuOrderStore {
    static let storageKey = "hub.modifier.menuOrder"
    static let defaultOrder: [String] = [
        "speedAndSkip",
        "quickSave",
        "restart",
        "audioMixer",
        "actions",
        "display",
        "aiTranslate",
        "modifier",
        "live",
    ]

    static func normalize(_ raw: [String]?) -> [String] {
        let valid = Set(defaultOrder)
        var out: [String] = []
        if let raw {
            for item in raw where valid.contains(item) && !out.contains(item) {
                out.append(item)
            }
        }
        for item in defaultOrder where !out.contains(item) {
            out.append(item)
        }
        return out
    }

    static func load(defaults: UserDefaults = .standard) -> [String] {
        normalize(defaults.stringArray(forKey: storageKey))
    }

    static func save(_ order: [String], defaults: UserDefaults = .standard) -> [String] {
        let norm = normalize(order)
        if norm == defaultOrder {
            defaults.removeObject(forKey: storageKey)
        } else {
            defaults.set(norm, forKey: storageKey)
        }
        return norm
    }
}

enum HubAudioMixerStore {
    static let keyPrefix = "alicehub.audioMixer."
    static let envKey = "ALICEHUB_AUDIO_MIXER"

    struct Values: Equatable, Sendable {
        var master: Int = 100
        var bgm: Int = 100
        var se: Int = 100
        var voice: Int = 100
        var muteMask: UInt32 = 0

        var isDefault: Bool {
            master == 100 && bgm == 100 && se == 100 && voice == 100 && (muteMask & 0x0F) == 0
        }

        func clamped() -> Values {
            Values(
                master: min(150, max(0, master)),
                bgm: min(200, max(0, bgm)),
                se: min(200, max(0, se)),
                voice: min(200, max(0, voice)),
                muteMask: muteMask & 0x0F
            )
        }

        var envString: String? {
            let c = clamped()
            guard !c.isDefault else { return nil }
            return "\(c.master),\(c.bgm),\(c.se),\(c.voice),\(c.muteMask)"
        }

        static func parse(_ raw: String?) -> Values {
            guard let trimmed = raw?.trimmingCharacters(in: .whitespacesAndNewlines), !trimmed.isEmpty else {
                return Values()
            }
            let parts = trimmed.split(separator: ",").map { String($0).trimmingCharacters(in: .whitespaces) }
            guard parts.count == 5,
                  let m = Int(parts[0]),
                  let b = Int(parts[1]),
                  let s = Int(parts[2]),
                  let v = Int(parts[3]),
                  let mask = UInt32(parts[4]) else {
                return Values()
            }
            return Values(master: m, bgm: b, se: s, voice: v, muteMask: mask).clamped()
        }
    }

    static func key(for gameID: String) -> String {
        keyPrefix + gameID
    }

    static func load(for gameID: String, defaults: UserDefaults = .standard) -> Values {
        guard !gameID.isEmpty else { return Values() }
        return Values.parse(defaults.string(forKey: key(for: gameID)))
    }

    static func save(_ values: Values, for gameID: String, defaults: UserDefaults = .standard) {
        guard !gameID.isEmpty else { return }
        let clamped = values.clamped()
        let storageKey = key(for: gameID)
        if clamped.isDefault {
            defaults.removeObject(forKey: storageKey)
        } else {
            defaults.set("\(clamped.master),\(clamped.bgm),\(clamped.se),\(clamped.voice),\(clamped.muteMask)", forKey: storageKey)
        }
    }

    static func envValue(for gameID: String, defaults: UserDefaults = .standard) -> String? {
        load(for: gameID, defaults: defaults).envString
    }
}

enum GameUpscaling {
    enum Mode: String, CaseIterable, Identifiable {
        case standard = "default"
        case anime4k
        case fsr
        case cas
        case lanczos
        case catmullRom = "catmull_rom"
        case xbrz
        case sharpBilinear = "sharp_bilinear"
        case nearest

        static let environmentKey = "ALICEHUB_UPSCALER"
        static let strengthEnvironmentKey = "ALICEHUB_UPSCALER_STRENGTH"
        static let deblurEnvironmentKey = "ALICEHUB_UPSCALER_DEBLUR"
        static let edgeThresholdEnvironmentKey = "ALICEHUB_UPSCALER_EDGE_THRESHOLD"
        static let softnessEnvironmentKey = "ALICEHUB_UPSCALER_SOFTNESS"
        static let antiRingEnvironmentKey = "ALICEHUB_UPSCALER_ANTI_RING"
        static let vibranceEnvironmentKey = "ALICEHUB_UPSCALER_VIBRANCE"
        static let gammaEnvironmentKey = "ALICEHUB_UPSCALER_GAMMA"
        static let minScaleEnvironmentKey = "ALICEHUB_UPSCALER_MIN_SCALE"
        static let allEnvironmentKeys = [
            environmentKey,
            strengthEnvironmentKey,
            deblurEnvironmentKey,
            edgeThresholdEnvironmentKey,
            softnessEnvironmentKey,
            antiRingEnvironmentKey,
            vibranceEnvironmentKey,
            gammaEnvironmentKey,
            minScaleEnvironmentKey
        ]

        var id: Self { self }

        var labelKey: String {
            switch self {
            case .standard: return "默认"
            case .anime4k: return "Anime4K"
            case .fsr: return "AMD FSR 1.0"
            case .cas: return "FidelityFX CAS"
            case .lanczos: return "Lanczos"
            case .catmullRom: return "Catmull-Rom"
            case .xbrz: return "xBR 矢量化"
            case .sharpBilinear: return "锐利像素"
            case .nearest: return "最近邻"
            }
        }

        var badgeKey: String {
            switch self {
            case .standard: return "原生"
            case .anime4k: return "动漫线条"
            case .fsr: return "空间超清"
            case .cas: return "文字锐化"
            case .lanczos: return "高清平滑"
            case .catmullRom: return "双三次柔润"
            case .xbrz: return "斜线矢量"
            case .sharpBilinear: return "均匀像素"
            case .nearest: return "复古像素"
            }
        }

        var descriptionKey: String {
            switch self {
            case .standard: return "引擎默认双线性缩放，无额外显卡或处理器开销。"
            case .anime4k: return "面向二次元立绘与 CG 的边缘重建超分，强化线条轮廓与清晰度。"
            case .fsr: return "边缘自适应空间超分（EASU）配合 RCAS 锐化，适合高倍率高清放大。"
            case .cas: return "轻量级对比度自适应锐化，有效提升对话框文字与背景细节锐度。"
            case .lanczos: return "4×4 Sinc 高精度重采样，兼顾色彩过渡自然与边缘轮廓还原。"
            case .catmullRom: return "4×4 双三次样条插值，渐变柔和且过冲极小，适合厚涂与渐变 CG。"
            case .xbrz: return "基于 YUV 感知色差的斜线边缘矢量化，显著抚平经典低分辨率立绘锯齿。"
            case .sharpBilinear: return "亚像素级锐利双线性缩放，在非整数倍屏幕上兼顾像素锐度与比例均匀。"
            case .nearest: return "保留原始像素硬边缘，适合原汁原味复古像素画风。"
            }
        }

        var supportsStrength: Bool {
            switch self {
            case .anime4k, .fsr, .cas, .lanczos, .catmullRom, .xbrz: return true
            case .standard, .sharpBilinear, .nearest: return false
            }
        }

        var defaultStrength: Int {
            switch self {
            case .anime4k: return 80
            case .fsr: return 85
            case .cas: return 75
            case .xbrz: return 100
            case .standard, .lanczos, .catmullRom, .sharpBilinear, .nearest: return 0
            }
        }

        var supportsDeblur: Bool { self == .anime4k }

        var supportsEdgeThreshold: Bool {
            switch self {
            case .anime4k, .fsr, .cas, .xbrz: return true
            default: return false
            }
        }

        var defaultEdgeThreshold: Int {
            switch self {
            case .anime4k, .fsr: return 15
            case .cas: return 10
            case .xbrz: return 20
            default: return 0
            }
        }

        var supportsSoftness: Bool {
            self != .standard && self != .nearest
        }

        var defaultSoftness: Int {
            self == .sharpBilinear ? 25 : 0
        }

        var supportsAntiRinging: Bool {
            switch self {
            case .anime4k, .fsr, .lanczos, .catmullRom: return true
            default: return false
            }
        }

        var defaultMinScalePercent: Int { self == .anime4k ? 120 : 100 }
    }

    struct Config: Equatable {
        var mode: Mode
        var strength: Int
        var deblur: Int
        var edgeThreshold: Int = 0
        var softness: Int = 0
        var antiRinging: Bool
        var vibrance: Int = 0
        var gammaPercent: Int = 100
        var minScalePercent: Int

        static let standard = Config(
            mode: .standard, strength: 0, deblur: 0, edgeThreshold: 0, softness: 0,
            antiRinging: false, vibrance: 0, gammaPercent: 100, minScalePercent: 100
        )

        static func defaults(for mode: Mode) -> Config {
            guard mode != .standard else { return .standard }
            return Config(
                mode: mode,
                strength: mode.defaultStrength,
                deblur: 0,
                edgeThreshold: mode.defaultEdgeThreshold,
                softness: mode.defaultSoftness,
                antiRinging: mode.supportsAntiRinging,
                vibrance: 0,
                gammaPercent: 100,
                minScalePercent: mode.defaultMinScalePercent
            )
        }

        func normalized() -> Config {
            guard mode != .standard else { return .standard }
            return Config(
                mode: mode,
                strength: mode.supportsStrength ? min(max(strength, 0), 200) : 0,
                deblur: mode.supportsDeblur ? min(max(deblur, 0), 100) : 0,
                edgeThreshold: mode.supportsEdgeThreshold ? min(max(edgeThreshold, 0), 100) : 0,
                softness: mode.supportsSoftness ? min(max(softness, 0), 100) : 0,
                antiRinging: mode.supportsAntiRinging ? antiRinging : false,
                vibrance: min(max(vibrance, -50), 50),
                gammaPercent: min(max(gammaPercent, 70), 130),
                minScalePercent: min(max(minScalePercent, 100), 200)
            )
        }

        var isModeDefaults: Bool {
            let n = normalized()
            return n == .defaults(for: n.mode)
        }

        func serialized() -> String {
            let n = normalized()
            guard n.mode != .standard else { return Mode.standard.rawValue }
            if n.isModeDefaults { return n.mode.rawValue }
            var parts = [n.mode.rawValue]
            if n.mode.supportsStrength { parts.append("strength=\(n.strength)") }
            if n.mode.supportsDeblur { parts.append("deblur=\(n.deblur)") }
            if n.mode.supportsEdgeThreshold { parts.append("edge=\(n.edgeThreshold)") }
            if n.mode.supportsSoftness { parts.append("soft=\(n.softness)") }
            if n.mode.supportsAntiRinging { parts.append("ar=\(n.antiRinging ? 1 : 0)") }
            if n.vibrance != 0 { parts.append("vib=\(n.vibrance)") }
            if n.gammaPercent != 100 { parts.append("gamma=\(n.gammaPercent)") }
            parts.append("min=\(n.minScalePercent)")
            return parts.joined(separator: ";")
        }

        static func parse(_ raw: String?) -> Config {
            guard let trimmed = raw?.trimmingCharacters(in: .whitespacesAndNewlines), !trimmed.isEmpty else {
                return .standard
            }
            let parts = trimmed.split(separator: ";").map { String($0).trimmingCharacters(in: .whitespaces) }
            guard let first = parts.first?.lowercased(), let mode = Mode(rawValue: first), mode != .standard else {
                return .standard
            }
            var cfg = defaults(for: mode)
            for part in parts.dropFirst() {
                let pair = part.split(separator: "=", maxSplits: 1)
                guard pair.count == 2 else { continue }
                let k = pair[0].trimmingCharacters(in: .whitespaces).lowercased()
                let v = pair[1].trimmingCharacters(in: .whitespaces)
                switch k {
                case "strength":
                    if let n = Int(v) { cfg.strength = n }
                case "deblur":
                    if let n = Int(v) { cfg.deblur = n }
                case "edge", "edge_threshold":
                    if let n = Int(v) { cfg.edgeThreshold = n }
                case "soft", "softness":
                    if let n = Int(v) { cfg.softness = n }
                case "ar", "antiring", "anti_ring":
                    let low = v.lowercased()
                    if low == "1" || low == "true" { cfg.antiRinging = true }
                    else if low == "0" || low == "false" { cfg.antiRinging = false }
                case "vib", "vibrance":
                    if let n = Int(v) { cfg.vibrance = n }
                case "gamma":
                    if let n = Int(v) { cfg.gammaPercent = n }
                case "min", "minscale", "min_scale":
                    if let n = Int(v) { cfg.minScalePercent = n }
                default:
                    break
                }
            }
            return cfg.normalized()
        }

        var environmentVariables: [String: String] {
            let n = normalized()
            if n.mode == .standard {
                return [Mode.environmentKey: Mode.standard.rawValue]
            }
            var env: [String: String] = [
                Mode.environmentKey: n.mode.rawValue,
                Mode.vibranceEnvironmentKey: String(n.vibrance),
                Mode.gammaEnvironmentKey: String(n.gammaPercent),
                Mode.minScaleEnvironmentKey: String(n.minScalePercent)
            ]
            if n.mode.supportsStrength {
                env[Mode.strengthEnvironmentKey] = String(n.strength)
            }
            if n.mode.supportsDeblur {
                env[Mode.deblurEnvironmentKey] = String(n.deblur)
            }
            if n.mode.supportsEdgeThreshold {
                env[Mode.edgeThresholdEnvironmentKey] = String(n.edgeThreshold)
            }
            if n.mode.supportsSoftness {
                env[Mode.softnessEnvironmentKey] = String(n.softness)
            }
            if n.mode.supportsAntiRinging {
                env[Mode.antiRingEnvironmentKey] = n.antiRinging ? "1" : "0"
            }
            return env
        }

        var modifierPayload: [String: Any] {
            let n = normalized()
            if n.mode == .standard {
                return ["mode": Mode.standard.rawValue]
            }
            var payload: [String: Any] = [
                "mode": n.mode.rawValue,
                "vibrance": n.vibrance,
                "gamma": n.gammaPercent,
                "minScale": n.minScalePercent,
            ]
            if n.mode.supportsStrength {
                payload["strength"] = n.strength
            }
            if n.mode.supportsDeblur {
                payload["deblur"] = n.deblur
            }
            if n.mode.supportsEdgeThreshold {
                payload["edgeThreshold"] = n.edgeThreshold
            }
            if n.mode.supportsSoftness {
                payload["softness"] = n.softness
            }
            if n.mode.supportsAntiRinging {
                payload["antiRing"] = n.antiRinging ? 1 : 0
            }
            return payload
        }

        var modifierJSON: String? {
            guard let data = try? JSONSerialization.data(withJSONObject: modifierPayload, options: [.sortedKeys]),
                  let json = String(data: data, encoding: .utf8) else { return nil }
            return json
        }

        var matchingPreset: Preset? {
            let n = normalized()
            return Preset.allCases.first { $0.config.normalized() == n }
        }

        func shortSummary(localized: (String) -> String) -> String {
            let n = normalized()
            let label = localized(n.mode.labelKey)
            switch n.mode {
            case .standard, .nearest:
                return label
            case .anime4k:
                return n.deblur > 0 ? "\(label) \(n.strength)% · +\(n.deblur)%" : "\(label) \(n.strength)%"
            case .fsr, .cas, .xbrz:
                return "\(label) \(n.strength)%"
            case .lanczos, .catmullRom:
                return n.strength > 0 ? "\(label) +\(n.strength)%" : label
            case .sharpBilinear:
                return "\(label) \(n.softness)%"
            }
        }
    }

    enum Preset: String, CaseIterable, Identifiable {
        case original
        case animeBalanced
        case animeCrisp
        case fsrUltra
        case sharpText
        case softHD
        case pixelVector
        case retroSharp

        var id: Self { self }

        var labelKey: String {
            switch self {
            case .original: return "默认原画"
            case .animeBalanced: return "动漫均衡"
            case .animeCrisp: return "线条极清"
            case .fsrUltra: return "FSR 超清"
            case .sharpText: return "锐利文字"
            case .softHD: return "柔润高清"
            case .pixelVector: return "像素矢量"
            case .retroSharp: return "复古锐利"
            }
        }

        var config: Config {
            switch self {
            case .original:
                return .standard
            case .animeBalanced:
                return Config(mode: .anime4k, strength: 80, deblur: 0, edgeThreshold: 15, softness: 0, antiRinging: true, vibrance: 0, gammaPercent: 100, minScalePercent: 120)
            case .animeCrisp:
                return Config(mode: .anime4k, strength: 130, deblur: 50, edgeThreshold: 20, softness: 0, antiRinging: true, vibrance: 10, gammaPercent: 100, minScalePercent: 110)
            case .fsrUltra:
                return Config(mode: .fsr, strength: 95, deblur: 0, edgeThreshold: 15, softness: 0, antiRinging: true, vibrance: 5, gammaPercent: 100, minScalePercent: 100)
            case .sharpText:
                return Config(mode: .cas, strength: 85, deblur: 0, edgeThreshold: 10, softness: 0, antiRinging: false, vibrance: 0, gammaPercent: 100, minScalePercent: 100)
            case .softHD:
                return Config(mode: .catmullRom, strength: 15, deblur: 0, edgeThreshold: 0, softness: 15, antiRinging: true, vibrance: 5, gammaPercent: 100, minScalePercent: 100)
            case .pixelVector:
                return Config(mode: .xbrz, strength: 100, deblur: 0, edgeThreshold: 20, softness: 10, antiRinging: false, vibrance: 0, gammaPercent: 100, minScalePercent: 100)
            case .retroSharp:
                return Config(mode: .sharpBilinear, strength: 0, deblur: 0, edgeThreshold: 0, softness: 25, antiRinging: false, vibrance: 0, gammaPercent: 100, minScalePercent: 100)
            }
        }
    }

    static let keyPrefix = "hub.upscaler."
    static let didChangeNotification = Notification.Name("AliceHubUpscalingDidChange")

    static func key(for gameID: String) -> String {
        keyPrefix + gameID
    }

    static func load(for gameID: String, defaults: UserDefaults = .standard) -> Config {
        guard !gameID.isEmpty else { return .standard }
        return Config.parse(defaults.string(forKey: key(for: gameID)))
    }

    static func save(_ config: Config, for gameID: String, defaults: UserDefaults = .standard) {
        guard !gameID.isEmpty else { return }
        let storageKey = key(for: gameID)
        let normalized = config.normalized()
        if normalized.mode == .standard {
            defaults.removeObject(forKey: storageKey)
        } else {
            defaults.set(normalized.serialized(), forKey: storageKey)
        }
        NotificationCenter.default.post(
            name: didChangeNotification,
            object: nil,
            userInfo: ["gameID": gameID]
        )
    }
}

enum HubTargetFps: Int, CaseIterable, Identifiable {
    case auto = 0
    case fps30 = 30
    case fps60 = 60
    case fps90 = 90
    case fps120 = 120
    case fps144 = 144

    static let storageKey = "hub.targetFps"
    static let envKey = "ALICEHUB_TARGET_FPS"

    var id: Int { rawValue }

    var envValue: String? {
        self == .auto ? nil : String(rawValue)
    }

    var labelKey: String {
        self == .auto ? "自动" : "\(rawValue) FPS"
    }

    static func resolve(_ raw: Int) -> Self {
        Self(rawValue: raw) ?? .auto
    }

    static func current(defaults: UserDefaults = .standard) -> Self {
        resolve(defaults.integer(forKey: storageKey))
    }
}

struct CustomFontItem: Identifiable, Equatable {
    let name: String
    let url: URL
    var id: String { name }
}

struct CustomFontStore {
    enum FontError: Error, Equatable {
        case unsupportedFormat
        case emptyFile

        var localizationKey: String {
            switch self {
            case .unsupportedFormat:
                return "不支持的字体格式，请选择 TTF、OTF、TTC 或 OTC 文件。"
            case .emptyFile:
                return "所选字体文件为空。"
            }
        }
    }

    static let supportedExtensions: Set<String> = ["ttf", "otf", "ttc", "otc"]
    static let keyPrefix = "hub.customFont."

    let documents: URL
    let defaults: UserDefaults

    init(documents: URL, defaults: UserDefaults = .standard) {
        self.documents = documents
        self.defaults = defaults
    }

    var fontsDirectory: URL {
        documents.appendingPathComponent("Fonts", isDirectory: true)
    }

    static func isSupportedFontName(_ fileName: String) -> Bool {
        let trimmed = fileName.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let dot = trimmed.lastIndex(of: "."), dot > trimmed.startIndex else { return false }
        let ext = String(trimmed[trimmed.index(after: dot)...]).lowercased()
        return supportedExtensions.contains(ext)
    }

    static func sanitizeFontFileName(_ rawName: String?) -> String? {
        guard let rawName else { return nil }
        let normalized = rawName.trimmingCharacters(in: .whitespacesAndNewlines)
            .replacingOccurrences(of: "\\", with: "/")
        let base = normalized.split(separator: "/").last.map(String.init)?
            .trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        guard !base.isEmpty else { return nil }
        let forbidden: Set<Character> = ["\\", "/", ":", "*", "?", "\"", "<", ">", "|"]
        let cleaned = String(base.filter { ch in
            guard let scalar = ch.unicodeScalars.first, ch.unicodeScalars.count == 1 else {
                return !forbidden.contains(ch)
            }
            return scalar.value >= 0x20 && !forbidden.contains(ch)
        }).trimmingCharacters(in: .whitespacesAndNewlines)
        guard !cleaned.isEmpty, !cleaned.hasPrefix("."), cleaned.count <= 120,
              isSupportedFontName(cleaned) else {
            return nil
        }
        return cleaned
    }

    func listFonts() -> [CustomFontItem] {
        let fm = FileManager.default
        guard let entries = try? fm.contentsOfDirectory(
            at: fontsDirectory,
            includingPropertiesForKeys: [.isRegularFileKey, .isSymbolicLinkKey],
            options: [.skipsHiddenFiles]
        ) else {
            return []
        }
        return entries.compactMap { url -> CustomFontItem? in
            let name = url.lastPathComponent
            guard Self.isSupportedFontName(name),
                  let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey]),
                  values.isRegularFile == true, values.isSymbolicLink != true else {
                return nil
            }
            return CustomFontItem(name: name, url: url)
        }.sorted {
            $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending
        }
    }

    func selectedFontName(for gameID: String) -> String? {
        guard !gameID.isEmpty else { return nil }
        return Self.sanitizeFontFileName(defaults.string(forKey: Self.keyPrefix + gameID))
    }

    func setSelectedFont(_ fileName: String?, for gameID: String) {
        guard !gameID.isEmpty else { return }
        if let fileName, let clean = Self.sanitizeFontFileName(fileName) {
            defaults.set(clean, forKey: Self.keyPrefix + gameID)
        } else {
            defaults.removeObject(forKey: Self.keyPrefix + gameID)
        }
    }

    func resolveFontURL(for gameID: String) -> URL? {
        guard let name = selectedFontName(for: gameID) else { return nil }
        let url = fontsDirectory.appendingPathComponent(name)
        guard let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey]),
              values.isRegularFile == true, values.isSymbolicLink != true else {
            return nil
        }
        return url
    }

    static func computeFontID(for path: String?) -> String {
        guard let path = path?.trimmingCharacters(in: .whitespacesAndNewlines), !path.isEmpty else {
            return "default"
        }
        guard let data = try? Data(contentsOf: URL(fileURLWithPath: path), options: [.mappedIfSafe]), !data.isEmpty else {
            return "default"
        }
        let digest = Insecure.MD5.hash(data: data)
        return digest.map { String(format: "%02x", $0) }.joined()
    }

    func activeFontID(for gameID: String) -> String {
        Self.computeFontID(for: resolveFontURL(for: gameID)?.path)
    }

    @discardableResult
    func importFont(from sourceURL: URL) throws -> CustomFontItem {
        guard let safeName = Self.sanitizeFontFileName(sourceURL.lastPathComponent) else {
            throw FontError.unsupportedFormat
        }
        let fm = FileManager.default
        try fm.createDirectory(at: fontsDirectory, withIntermediateDirectories: true)
        let data = try Data(contentsOf: sourceURL)
        guard !data.isEmpty else {
            throw FontError.emptyFile
        }
        let existing = fontsDirectory.appendingPathComponent(safeName)
        if let existingValues = try? existing.resourceValues(forKeys: [.isRegularFileKey]),
           existingValues.isRegularFile == true,
           let existingData = try? Data(contentsOf: existing),
           existingData == data {
            return CustomFontItem(name: safeName, url: existing)
        }
        let target = nextAvailableURL(for: safeName, fileManager: fm)
        try data.write(to: target, options: .atomic)
        return CustomFontItem(name: target.lastPathComponent, url: target)
    }

    func deleteFont(named fileName: String) throws {
        guard let clean = Self.sanitizeFontFileName(fileName) else {
            throw FontError.unsupportedFormat
        }
        let fm = FileManager.default
        let target = fontsDirectory.appendingPathComponent(clean)
        if fm.fileExists(atPath: target.path) {
            try fm.removeItem(at: target)
        }
        for (key, value) in defaults.dictionaryRepresentation()
            where key.hasPrefix(Self.keyPrefix) && (value as? String) == clean {
            defaults.removeObject(forKey: key)
        }
    }

    private func nextAvailableURL(for safeName: String, fileManager fm: FileManager) -> URL {
        let initial = fontsDirectory.appendingPathComponent(safeName)
        if !fm.fileExists(atPath: initial.path) {
            return initial
        }
        let nsName = safeName as NSString
        let ext = nsName.pathExtension
        let stem = nsName.deletingPathExtension
        for index in 2...999 {
            let candidate = fontsDirectory.appendingPathComponent("\(stem)-\(index).\(ext)")
            if !fm.fileExists(atPath: candidate.path) {
                return candidate
            }
        }
        return fontsDirectory.appendingPathComponent("\(stem)-\(UUID().uuidString.prefix(8)).\(ext)")
    }
}
