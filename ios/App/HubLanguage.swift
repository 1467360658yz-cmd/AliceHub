import Foundation
import CoreFoundation

enum HubLanguage: String, CaseIterable, Identifiable {
    static let storageKey = "hub.language"

    case system, traditionalChinese = "zh-Hant", chinese = "zh-Hans", japanese = "ja", english = "en"

    init(locale: Locale) {
        self = Self.system.resolved(preferredLanguages: [locale.identifier])
    }

    var id: String { rawValue }

    var title: String {
        switch self {
        case .system: return "跟随系统"
        case .chinese: return "简体中文"
        case .traditionalChinese: return "繁體中文"
        case .japanese: return "日本語"
        case .english: return "English"
        }
    }

    static var current: Self {
        Self(rawValue: UserDefaults.standard.string(forKey: storageKey) ?? "") ?? .system
    }

    func resolved(preferredLanguages: [String] = Locale.preferredLanguages) -> Self {
        guard self == .system else { return self }
        for language in preferredLanguages {
            switch Locale(identifier: language).languageCode {
#if os(macOS)
            case "zh": return language.contains("Hant") || language.contains("TW") || language.contains("HK") ? .traditionalChinese : .chinese
#else
            case "zh": return .chinese
#endif
            case "ja": return .japanese
            case "en": return .english
            default: continue
            }
        }
        return .english
    }

    private struct ResolvedBundle {
        let primary: Bundle?
        let fallback: Bundle?
        let hasNativeZhHant: Bool
    }

    private static let bundleCacheLock = NSLock()
    private static var bundleCache: [String: ResolvedBundle] = [:]
    private static let simplifiedToTraditional = StringTransform("Simplified-Traditional")
    private static let missingSentinel = "\u{1F}__ALICEHUB_MISSING__\u{1F}"

    private static func loadSubBundle(code: String, in bundle: Bundle) -> Bundle? {
        if let url = bundle.url(forResource: code, withExtension: "lproj"),
           let sub = Bundle(url: url) {
            return sub
        }
        guard let url = bundle.resourceURL?.appendingPathComponent(code + ".lproj", isDirectory: true) else {
            return nil
        }
        return Bundle(url: url)
    }

    private static func resolvedBundle(for language: HubLanguage, in bundle: Bundle) -> ResolvedBundle {
        let cacheKey = bundle.bundlePath + "\0" + language.rawValue
        bundleCacheLock.lock()
        if let cached = bundleCache[cacheKey] {
            bundleCacheLock.unlock()
            return cached
        }
        bundleCacheLock.unlock()

        let primary = loadSubBundle(code: language.rawValue, in: bundle)
        let fallback: Bundle? = language == .traditionalChinese
            ? loadSubBundle(code: Self.chinese.rawValue, in: bundle)
            : nil
        let resolved = ResolvedBundle(
            primary: primary,
            fallback: fallback,
            hasNativeZhHant: language == .traditionalChinese && primary != nil
        )
        bundleCacheLock.lock()
        bundleCache[cacheKey] = resolved
        bundleCacheLock.unlock()
        return resolved
    }

    var locale: Locale {
        let language = resolved()
        if language == .traditionalChinese,
           !Self.resolvedBundle(for: .traditionalChinese, in: .main).hasNativeZhHant {
            return Locale(identifier: Self.chinese.rawValue)
        }
        return Locale(identifier: language.rawValue)
    }

    func text(_ key: String, table: String? = nil, arguments: [CVarArg] = [], bundle: Bundle = .main) -> String {
        let language = resolved()
        let resolved = Self.resolvedBundle(for: language, in: bundle)
        let format: String
        if language == .traditionalChinese {
            if resolved.hasNativeZhHant, let primary = resolved.primary {
                let native = primary.localizedString(forKey: key, value: Self.missingSentinel, table: table)
                if native != Self.missingSentinel {
                    format = native
                } else {
                    let rawFormat = resolved.fallback?.localizedString(forKey: key, value: key, table: table) ?? key
                    format = rawFormat.applyingTransform(Self.simplifiedToTraditional, reverse: false) ?? rawFormat
                }
            } else {
                let rawFormat = resolved.fallback?.localizedString(forKey: key, value: key, table: table) ?? key
                format = rawFormat.applyingTransform(Self.simplifiedToTraditional, reverse: false) ?? rawFormat
            }
        } else {
            format = resolved.primary?.localizedString(forKey: key, value: key, table: table) ?? key
        }
        return arguments.isEmpty ? format : String(format: format, locale: language.locale, arguments: arguments)
    }
}

func hubText(_ key: String, _ arguments: CVarArg...) -> String {
    HubLanguage.current.text(key, arguments: arguments)
}

enum HubTransferActivity {
    private static let lock = NSLock()
    private static var activeTokens: Set<UUID> = []

    static var isActive: Bool {
        lock.lock()
        defer { lock.unlock() }
        return !activeTokens.isEmpty
    }

    static func setActive(_ active: Bool, token: UUID) {
        lock.lock()
        if active {
            activeTokens.insert(token)
        } else {
            activeTokens.remove(token)
        }
        lock.unlock()
    }
}

enum CjkTextCodec {
    static let gbk = CFStringConvertEncodingToNSStringEncoding(CFStringEncoding(CFStringEncodings.GBK_95.rawValue))
    static let sjis = String.Encoding.shiftJIS.rawValue
    private static let gb18030 = CFStringConvertEncodingToNSStringEncoding(CFStringEncoding(CFStringEncodings.GB_18030_2000.rawValue))
    private static let cp932 = CFStringConvertEncodingToNSStringEncoding(CFStringConvertWindowsCodepageToEncoding(932))
    private static let big5 = CFStringConvertEncodingToNSStringEncoding(CFStringEncoding(CFStringEncodings.big5.rawValue))

    private static func isAsciiLetter(_ b: UInt8) -> Bool {
        (0x41...0x5A).contains(b) || (0x61...0x7A).contains(b)
    }

    private static func isCp1252PunctOrAccented(_ b: UInt8) -> Bool {
        b == 0x85 || (0x91...0x94).contains(b) || b == 0x96 || b == 0x97 || b == 0x99 ||
            b == 0xA9 || b == 0xAE || b == 0xB0 ||
            ((0xC0...0xFF).contains(b) && b != 0xD7 && b != 0xF7)
    }

    private static func isEnglishContractionAfterApostrophe(_ rawBytes: [UInt8], at idx: Int) -> Bool {
        guard idx >= 1, isAsciiLetter(rawBytes[idx - 1]), idx + 1 < rawBytes.count else { return false }
        let prev = rawBytes[idx - 1]
        let hasTwoLetters = idx >= 2 && isAsciiLetter(rawBytes[idx - 2])
        let isStandaloneI = prev == 0x49 && (idx == 1 || !isAsciiLetter(rawBytes[idx - 2]))
        guard hasTwoLetters || isStandaloneI else { return false }
        let n1 = rawBytes[idx + 1]
        let l1 = (0x41...0x5A).contains(n1) ? n1 + 32 : n1
        let n2: Int = idx + 2 < rawBytes.count ? Int(rawBytes[idx + 2]) : -1
        let l2 = (0x41...0x5A).contains(n2) ? n2 + 32 : n2
        let n3: Int = idx + 3 < rawBytes.count ? Int(rawBytes[idx + 3]) : -1
        let n2NotLetter = n2 < 0 || !isAsciiLetter(UInt8(n2))
        let n3NotLetter = n3 < 0 || !isAsciiLetter(UInt8(n3))
        if isStandaloneI {
            switch l1 {
            case 0x6D, 0x64: return n2NotLetter
            case 0x76: return l2 == 0x65 && n3NotLetter
            case 0x6C: return l2 == 0x6C && n3NotLetter
            default: return false
            }
        }
        switch l1 {
        case 0x73, 0x74, 0x64, 0x6D: return n2NotLetter
        case 0x72, 0x76: return l2 == 0x65 && n3NotLetter
        case 0x6C: return l2 == 0x6C && n3NotLetter
        default: return false
        }
    }

    private static func stemAsciiLettersAround(_ rawBytes: [UInt8], at idx: Int) -> Int {
        var segStart = idx
        while segStart > 0 && rawBytes[segStart - 1] != 0x2F && rawBytes[segStart - 1] != 0x5C {
            segStart -= 1
        }
        var segEnd = idx
        while segEnd < rawBytes.count && rawBytes[segEnd] != 0x2F && rawBytes[segEnd] != 0x5C {
            segEnd += 1
        }
        var lastDot = -1
        for k in segStart..<segEnd where rawBytes[k] == 0x2E {
            lastDot = k
        }
        let stemEnd = lastDot > segStart ? lastDot : segEnd
        var count = 0
        for k in segStart..<stemEnd where isAsciiLetter(rawBytes[k]) {
            count += 1
        }
        return count
    }

    static func looksLikeCp1252(_ rawBytes: [UInt8], sjisStrict: String?, gbkStrict: String?) -> Bool {
        var highCount = 0
        var hasAdjacentHigh = false
        var asciiLetters = 0
        var allCp1252Isolated = true
        var allStrictEvidence = true
        for i in rawBytes.indices {
            let b = rawBytes[i]
            if b < 0x80 {
                if isAsciiLetter(b) { asciiLetters += 1 }
                continue
            }
            highCount += 1
            let prev: Int = i > 0 ? Int(rawBytes[i - 1]) : -1
            let next: Int = i + 1 < rawBytes.count ? Int(rawBytes[i + 1]) : -1
            if prev >= 0x80 || next >= 0x80 {
                hasAdjacentHigh = true
                allCp1252Isolated = false
            }
            if !isCp1252PunctOrAccented(b) {
                allCp1252Isolated = false
            }
            let byteOk: Bool
            if (0x80...0x9F).contains(b) {
                if next >= 0x40 {
                    byteOk = b == 0x92 && isEnglishContractionAfterApostrophe(rawBytes, at: i)
                } else {
                    byteOk = isCp1252PunctOrAccented(b)
                }
            } else if (0xE0...0xEF).contains(b) {
                let stemLetters = stemAsciiLettersAround(rawBytes, at: i)
                let nextOk = next < 0 || (0x61...0x7A).contains(next) || next == 0x20 ||
                    next == 0x2E || next == 0x2D || next == 0x5F || next == 0x2F || next == 0x5C
                byteOk = nextOk && stemLetters >= 2 && (
                    (prev >= 0 && isAsciiLetter(UInt8(prev))) ||
                        ((0x61...0x7A).contains(next) && i + 2 < rawBytes.count && isAsciiLetter(rawBytes[i + 2]))
                )
            } else {
                let stemLetters = stemAsciiLettersAround(rawBytes, at: i)
                byteOk = isCp1252PunctOrAccented(b) && stemLetters >= 2 && (
                    (prev >= 0 && isAsciiLetter(UInt8(prev))) ||
                        ((0x61...0x7A).contains(next) && (prev < 0 || prev == 0x20 || prev == 0x2F || prev == 0x5C || prev == 0x2D || prev == 0x5F))
                )
            }
            if !byteOk { allStrictEvidence = false }
        }
        if highCount == 0 { return false }
        if sjisStrict == nil && gbkStrict == nil {
            return allCp1252Isolated || (asciiLetters >= 2 && !hasAdjacentHigh)
        }
        if !hasAdjacentHigh && allCp1252Isolated && allStrictEvidence && asciiLetters >= 2 {
            guard let sjisCandidate = sjisStrict else { return true }
            let hasKana = sjisCandidate.unicodeScalars.contains {
                (0x3041...0x309F).contains($0.value) || (0x30A1...0x30FF).contains($0.value)
            }
            if !hasKana { return true }
        }
        return false
    }

    static func decodeBestCjkText(_ data: Data, preferGbkOnTie: Bool = true,
                                  lossyDecode: ((Data, String) -> String)? = nil) -> String {
        if let utf8 = String(data: data, encoding: .utf8) { return utf8 }
        let bytes = Array(data)
        let sjisStrict = String(data: data, encoding: String.Encoding(rawValue: sjis))
        let gbkStrict = String(data: data, encoding: String.Encoding(rawValue: gbk))
            ?? String(data: data, encoding: String.Encoding(rawValue: gb18030))
        if looksLikeCp1252(bytes, sjisStrict: sjisStrict, gbkStrict: gbkStrict),
           let cp1252 = String(data: data, encoding: .windowsCP1252) {
            return cp1252
        }
        let japanese = sjisStrict
            ?? String(data: data, encoding: String.Encoding(rawValue: cp932))
            ?? lossyDecode?(data, "SHIFT_JIS")
            ?? "\u{FFFD}"
        let chinese = gbkStrict
            ?? lossyDecode?(data, "GBK")
            ?? "\u{FFFD}"
        func score(_ text: String) -> Int {
            text.unicodeScalars.reduce(0) { value, scalar in
                switch scalar.value {
                case 0xFFFD: return value - 25
                case 0x3041...0x309F, 0x30A1...0x30FF: return value + 4
                case 0xFF61...0xFF9F: return value - 6
                case 0xFF01...0xFF5E: return value + 2
                case 0x4E00...0x9FFF: return value + 1
                default: return value
                }
            }
        }
        var bonus = 0, penalty = 0, i = 0
        while i < bytes.count {
            let a = bytes[i]
            if a < 0x80 { i += 1; continue }
            if i + 1 < bytes.count {
                let b = bytes[i + 1]
                if (0xB0...0xF7).contains(a) && (0xA1...0xFE).contains(b) { bonus += 3 }
                else if (0x81...0x9F).contains(a) && b < 0xA1 { bonus -= 3 }
                i += 2
            } else { bonus -= 10; i += 1 }
        }
        i = 0
        while i + 1 < bytes.count {
            let a = bytes[i], b = bytes[i + 1]
            if a < 0x80 { i += 1; continue }
            if (0xB0...0xDF).contains(a) && (0xA1...0xFE).contains(b) { penalty -= 6; i += 2 }
            else { i += (0xA1...0xDF).contains(a) ? 1 : 2 }
        }
        let j = score(japanese) + penalty, c = score(chinese) + bonus
        return j > c || (j == c && !preferGbkOnTie) ? japanese : chinese
    }

    private enum Cp932ScalarClass {
        case ascii, kanaSym, jis1, jis2, halfwidth, ext, nonCp932, pua
    }

    private static func classifyCp932Scalar(_ scalar: UnicodeScalar) -> Cp932ScalarClass {
        let value = scalar.value
        if value < 0x80 { return .ascii }
        if (0xE000...0xF8FF).contains(value) || value == 0xFFFD { return .pua }
        guard let encoded = String(scalar).data(using: String.Encoding(rawValue: cp932), allowLossyConversion: false) else {
            return .nonCp932
        }
        if encoded.count == 1 { return .halfwidth }
        guard encoded.count == 2 else { return .ext }
        let code = (UInt16(encoded[0]) << 8) | UInt16(encoded[1])
        switch code {
        case 0x8140...0x81AC, 0x824F...0x8258, 0x829F...0x82F1, 0x8340...0x8396: return .kanaSym
        case 0x8260...0x8279, 0x8281...0x829A, 0x889F...0x9872: return .jis1
        case 0x989F...0xEAA4: return .jis2
        default: return .ext
        }
    }

    private static func isCommonBig5Scalar(_ scalar: UnicodeScalar) -> Bool {
        guard let encoded = String(scalar).data(using: String.Encoding(rawValue: big5), allowLossyConversion: false),
              encoded.count == 2 else { return false }
        let code = (UInt16(encoded[0]) << 8) | UInt16(encoded[1])
        return (0xA140...0xA3BF).contains(code) || (0xA440...0xC67E).contains(code)
    }

    private static func scoreJapanesePlausibility(_ text: String) -> Int {
        var score = 0
        for scalar in text.unicodeScalars {
            switch classifyCp932Scalar(scalar) {
            case .ascii: break
            case .kanaSym: score += 4
            case .jis1: score += 3
            case .jis2: score -= 1
            case .halfwidth, .ext, .nonCp932: score -= 4
            case .pua: score -= 20
            }
        }
        return score
    }

    static func repairSjisAsGbkMojibake(_ input: String) -> String {
        let separator = input.contains("\\") && !input.contains("/") ? "\\" : "/"
        return input.replacingOccurrences(of: "\\", with: "/").components(separatedBy: "/").map { segment in
            guard segment.unicodeScalars.contains(where: { $0.value >= 128 }),
                  let data = segment.data(using: String.Encoding(rawValue: gb18030), allowLossyConversion: false)
            else { return segment }
            let bytes = Array(data)
            var i = 0, pairs = 0
            while i < bytes.count {
                let a = bytes[i]
                if a < 0x80 { i += 1; continue }
                guard !(0xA1...0xDF).contains(a),
                      ((0x81...0x9F).contains(a) || (0xE0...0xEF).contains(a)), i + 1 < bytes.count else { return segment }
                let b = bytes[i + 1]
                guard ((0x40...0x7E).contains(b) || (0x80...0xFC).contains(b)), a < 0xA1 || b < 0xA1 else { return segment }
                pairs += 1
                i += 2
            }
            guard pairs > 0,
                  let repaired = String(data: data, encoding: String.Encoding(rawValue: cp932)) ?? String(data: data, encoding: .shiftJIS),
                  !repaired.contains("\u{FFFD}")
            else { return segment }
            let origNonAscii = segment.unicodeScalars.filter { $0.value >= 0x80 }.map(classifyCp932Scalar)
            if origNonAscii.allSatisfy({ $0 == .kanaSym || $0 == .jis1 }) { return segment }
            let decNonAscii = repaired.unicodeScalars.filter { $0.value >= 0x80 }.map(classifyCp932Scalar)
            if decNonAscii.contains(where: { $0 == .pua || $0 == .nonCp932 || $0 == .ext || $0 == .halfwidth }) { return segment }
            let decodedHasKana = repaired.unicodeScalars.contains {
                (0x3041...0x309F).contains($0.value) || (0x30A1...0x30FF).contains($0.value)
            }
            if !decodedHasKana {
                let origScalars = segment.unicodeScalars.filter { $0.value >= 0x80 }
                if !origScalars.isEmpty && origScalars.allSatisfy(isCommonBig5Scalar) { return segment }
            }
            let origScore = scoreJapanesePlausibility(segment)
            let decScore = scoreJapanesePlausibility(repaired)
            guard decScore > origScore && decScore > 0 else { return segment }
            return repaired
        }.joined(separator: separator)
    }
}

extension URL {
    /// Resolves the existing ancestor before appending missing components; Foundation does not resolve
    /// ancestor symlinks consistently when the full path does not exist.
    var canonicalFileURL: URL {
        var ancestor = standardizedFileURL
        var missing: [String] = []
        while ancestor.path != "/" && !FileManager.default.fileExists(atPath: ancestor.path) {
            missing.append(ancestor.lastPathComponent)
            ancestor.deleteLastPathComponent()
        }
        var resolved = ancestor.resolvingSymlinksInPath().standardizedFileURL
        for component in missing.reversed() { resolved.appendPathComponent(component) }
        return resolved
    }

    func relativeFilePath(to root: URL) -> String? {
        let path = canonicalFileURL.pathComponents
        let base = root.canonicalFileURL.pathComponents
        guard path.count > base.count, path.starts(with: base) else { return nil }
        return path.dropFirst(base.count).joined(separator: "/")
    }
}
