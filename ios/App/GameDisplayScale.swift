import Foundation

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
