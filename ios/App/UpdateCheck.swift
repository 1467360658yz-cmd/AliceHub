import Foundation

enum UpdateCheck {
    static let storageKey = "hub.checkForUpdates"
    private static let api = "https://api.github.com/repos/TomorrowX6/AliceHub"
    static let storeAltSourceURL = URL(string: "https://store.000.moe/altstore/source.json")!
    static let sideStoreURL = URL(string: "sidestore://source?url=https%3A%2F%2Fstore.000.moe%2Faltstore%2Fsource.json")!
    static let altStoreURL = URL(string: "altstore://source?url=https%3A%2F%2Fstore.000.moe%2Faltstore%2Fsource.json")!
#if os(macOS) && !ALICEHUB_IOS_TESTS
    #if arch(x86_64)
    static let macAssetSuffix = "-macos-x86_64.zip"
    static let macArch = "x86_64"
    static let storeMacLatestURL = URL(string: "https://store.000.moe/macos-intel/latest.json")!
    #else
    static let macAssetSuffix = "-macos-arm64.zip"
    static let macArch = "arm64"
    static let storeMacLatestURL = URL(string: "https://store.000.moe/macos/latest.json")!
    #endif
#endif

    struct ReleaseInfo: Identifiable, Equatable {
        var id: String { tag }
        let tag: String
        let title: String
        let notes: String
        let releaseURL: URL
        let ipaURLs: [URL]
        let ipaName: String
        let ipaSize: Int64
        let sha256: String?
    }

    enum CheckResult: Equatable {
        case updateAvailable(ReleaseInfo)
        case upToDate
        case failed
    }

    private struct GitHubAsset: Decodable {
        let name: String
        let size: Int64?
        let browser_download_url: String
    }

    private struct GitHubRelease: Decodable {
        let tag_name: String
        let name: String?
        let body: String?
        let html_url: String?
        let assets: [GitHubAsset]?
    }

    private struct Comparison: Decodable {
        let status: String
    }

    private struct AltSourceVersion: Decodable {
        let buildVersion: String?
        let localizedDescription: String?
        let downloadURL: String?
        let size: Int64?
        let sha256: String?
    }

    private struct AltSourceApp: Decodable {
        let bundleIdentifier: String?
        let downloadURL: String?
        let size: Int64?
        let versionDescription: String?
        let versions: [AltSourceVersion]?
    }

    private struct AltSourceRoot: Decodable {
        let apps: [AltSourceApp]?
    }

#if os(macOS) && !ALICEHUB_IOS_TESTS
    private struct DesktopStoreLatest: Decodable {
        let version: String?
        let published: String?
        let arch: String?
        let filename: String?
        let size: Int64?
        let sha256: String?
        let downloadUrl: String?
        let githubUrl: String?
    }
#endif

    static var currentVersionLabel: String {
        if let commit = Bundle.main.object(forInfoDictionaryKey: "AliceHubGitCommit") as? String,
           isSHA(commit, length: 7...40) {
            return String(commit.prefix(7))
        }
        return (Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String) ?? "0.1.0"
    }

    static func releaseURL(tag: String) -> URL {
        URL(string: "https://github.com/TomorrowX6/AliceHub/releases/tag/\(tag)")!
    }

    static func compareURL(commit: String, tag: String) -> URL? {
        guard isSHA(commit, length: 40...40), isSHA(tag, length: 7...40) else { return nil }
        return URL(string: "\(api)/compare/\(tag)...\(commit)?per_page=1")
    }

    static func isBehind(_ data: Data) -> Bool {
        (try? JSONDecoder().decode(Comparison.self, from: data))?.status == "behind"
    }

    private static func isSHA(_ value: String, length: ClosedRange<Int>) -> Bool {
        let bytes = value.utf8
        return length.contains(bytes.count) && bytes.allSatisfy {
            (48...57).contains($0) || (65...70).contains($0) || (97...102).contains($0)
        }
    }

    private static func extractTagFromIPAName(_ filename: String) -> String? {
        let prefix = "AliceHub-"
        guard filename.hasPrefix(prefix) else { return nil }
        let rest = filename.dropFirst(prefix.count)
        guard let dash = rest.firstIndex(of: "-") else { return nil }
        let candidate = String(rest[..<dash])
        return isSHA(candidate, length: 7...40) ? candidate : nil
    }

    static func parseGitHubRelease(_ data: Data) -> ReleaseInfo? {
        guard let rel = try? JSONDecoder().decode(GitHubRelease.self, from: data),
              isSHA(rel.tag_name, length: 7...40) else { return nil }
        let tag = rel.tag_name
        let title = (rel.name?.trimmingCharacters(in: .whitespacesAndNewlines)).flatMap { $0.isEmpty ? nil : $0 } ?? "AliceHub \(tag)"
        let notes = rel.body?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        let htmlURL: URL = {
            if let raw = rel.html_url, raw.hasPrefix("https://"), let url = URL(string: raw) {
                return url
            }
            return releaseURL(tag: tag)
        }()

        var ipaURLs = [URL]()
#if os(macOS) && !ALICEHUB_IOS_TESTS
        let assetSuffix = macAssetSuffix
        var ipaName = "AliceHub-\(tag)\(assetSuffix)"
#else
        let assetSuffix = ".ipa"
        var ipaName = "AliceHub-\(tag)-ios-unsigned.ipa"
#endif
        var ipaSize: Int64 = 0
        if let assets = rel.assets {
            for asset in assets {
                if asset.name.lowercased().hasSuffix(assetSuffix),
                   asset.browser_download_url.hasPrefix("https://"),
                   let url = URL(string: asset.browser_download_url) {
                    ipaURLs.append(url)
                    ipaName = asset.name
                    ipaSize = max(0, asset.size ?? 0)
                    break
                }
            }
        }
        return ReleaseInfo(
            tag: tag,
            title: title,
            notes: notes,
            releaseURL: htmlURL,
            ipaURLs: ipaURLs,
            ipaName: ipaName,
            ipaSize: ipaSize,
            sha256: nil
        )
    }

    static func parseAltStoreSource(_ data: Data, currentCommit: String, currentBuild: Int) -> ReleaseInfo? {
        guard let root = try? JSONDecoder().decode(AltSourceRoot.self, from: data),
              let app = root.apps?.first(where: { $0.bundleIdentifier == "io.github.alicehub" }) ?? root.apps?.first else {
            return nil
        }
        let latest = app.versions?.first
        guard let rawURL = latest?.downloadURL ?? app.downloadURL,
              rawURL.hasPrefix("https://"),
              let mirrorURL = URL(string: rawURL) else { return nil }
        let filename = mirrorURL.lastPathComponent
        guard filename.lowercased().hasSuffix(".ipa"),
              let tag = extractTagFromIPAName(filename) else { return nil }

        if currentCommit.lowercased().hasPrefix(tag.lowercased()) {
            return nil
        }
        guard let remoteBuildStr = latest?.buildVersion,
              let remoteBuild = Int(remoteBuildStr),
              currentBuild > 1,
              remoteBuild > currentBuild else {
            return nil
        }

        let sha = latest?.sha256.flatMap { isSHA($0, length: 64...64) ? $0.lowercased() : nil }
        let size = max(0, latest?.size ?? app.size ?? 0)
        let notes = (latest?.localizedDescription ?? app.versionDescription ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        var urls = [mirrorURL]
        if let ghURL = URL(string: "https://github.com/TomorrowX6/AliceHub/releases/download/\(tag)/\(filename)") {
            urls.append(ghURL)
        }
        return ReleaseInfo(
            tag: tag,
            title: "AliceHub \(tag)",
            notes: notes,
            releaseURL: releaseURL(tag: tag),
            ipaURLs: urls,
            ipaName: filename,
            ipaSize: size,
            sha256: sha
        )
    }

    static func mergeAltStoreMirror(_ release: ReleaseInfo, sourceData: Data?) -> ReleaseInfo {
        guard let data = sourceData,
              let root = try? JSONDecoder().decode(AltSourceRoot.self, from: data),
              let app = root.apps?.first(where: { $0.bundleIdentifier == "io.github.alicehub" }) ?? root.apps?.first else {
            return release
        }
        let latest = app.versions?.first
        guard let rawURL = latest?.downloadURL ?? app.downloadURL,
              rawURL.hasPrefix("https://"),
              let mirrorURL = URL(string: rawURL),
              let tag = extractTagFromIPAName(mirrorURL.lastPathComponent),
              tag.caseInsensitiveCompare(release.tag) == .orderedSame else {
            return release
        }

        var merged = [mirrorURL]
        for existing in release.ipaURLs where existing != mirrorURL {
            merged.append(existing)
        }
        let mirrorSha = latest?.sha256.flatMap { isSHA($0, length: 64...64) ? $0.lowercased() : nil }
        let mirrorSize = max(0, latest?.size ?? app.size ?? 0)
        return ReleaseInfo(
            tag: release.tag,
            title: release.title,
            notes: release.notes,
            releaseURL: release.releaseURL,
            ipaURLs: merged,
            ipaName: release.ipaName,
            ipaSize: release.ipaSize > 0 ? release.ipaSize : mirrorSize,
            sha256: release.sha256 ?? mirrorSha
        )
    }

#if os(macOS) && !ALICEHUB_IOS_TESTS
    private static func isSafeMacAssetName(_ name: String) -> Bool {
        !name.isEmpty &&
        !name.contains("/") &&
        !name.contains("\\") &&
        !name.contains("..") &&
        name.lowercased().hasSuffix(macAssetSuffix)
    }

    private static func parseISO8601Timestamp(_ raw: String?) -> TimeInterval? {
        guard let raw = raw?.trimmingCharacters(in: .whitespacesAndNewlines), !raw.isEmpty else { return nil }
        let withFractional = ISO8601DateFormatter()
        withFractional.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
        if let date = withFractional.date(from: raw) { return date.timeIntervalSince1970 }
        let basic = ISO8601DateFormatter()
        basic.formatOptions = [.withInternetDateTime]
        return basic.date(from: raw)?.timeIntervalSince1970
    }

    private static var currentBuildTimestamp: TimeInterval? {
        if let url = Bundle.main.url(forResource: "commit-epoch", withExtension: "txt"),
           let raw = try? String(contentsOf: url, encoding: .utf8)
               .trimmingCharacters(in: .whitespacesAndNewlines),
           let epoch = TimeInterval(raw), epoch > 0 {
            return epoch
        }
        if let raw = Bundle.main.object(forInfoDictionaryKey: "AliceHubCommitTimestamp") as? String,
           let epoch = TimeInterval(raw.trimmingCharacters(in: .whitespacesAndNewlines)), epoch > 0 {
            return epoch
        }
        return nil
    }

    static func parseMacStorePublished(_ data: Data) -> TimeInterval? {
        guard let meta = try? JSONDecoder().decode(DesktopStoreLatest.self, from: data) else { return nil }
        return parseISO8601Timestamp(meta.published)
    }

    static func isMacStoreReleaseNewer(_ data: Data, currentCommit: String, currentBuildTimestamp: TimeInterval?) -> Bool {
        guard let buildTimestamp = currentBuildTimestamp, buildTimestamp > 0,
              parseMacStoreLatest(data, currentCommit: currentCommit) != nil,
              let published = parseMacStorePublished(data) else {
            return false
        }
        return published > buildTimestamp
    }

    static func parseMacStoreLatest(_ data: Data, currentCommit: String) -> ReleaseInfo? {
        guard let meta = try? JSONDecoder().decode(DesktopStoreLatest.self, from: data),
              let tag = meta.version,
              isSHA(tag, length: 7...40),
              let rawURL = meta.downloadUrl,
              rawURL.hasPrefix("https://"),
              let mirrorURL = URL(string: rawURL) else { return nil }
        if let arch = meta.arch, arch.caseInsensitiveCompare(macArch) != .orderedSame {
            return nil
        }
        let filename = (meta.filename?.isEmpty == false ? meta.filename! : mirrorURL.lastPathComponent)
        guard isSafeMacAssetName(filename) else { return nil }
        if currentCommit.lowercased().hasPrefix(tag.lowercased()) {
            return nil
        }

        let sha = meta.sha256.flatMap { isSHA($0, length: 64...64) ? $0.lowercased() : nil }
        let size = max(0, meta.size ?? 0)
        var urls = [mirrorURL]
        if let rawGH = meta.githubUrl, rawGH.hasPrefix("https://"),
           let ghURL = URL(string: rawGH), ghURL != mirrorURL {
            urls.append(ghURL)
        } else if let ghURL = URL(string: "https://github.com/TomorrowX6/AliceHub/releases/download/\(tag)/\(filename)"),
                  ghURL != mirrorURL {
            urls.append(ghURL)
        }
        return ReleaseInfo(
            tag: tag,
            title: "AliceHub \(tag)",
            notes: "",
            releaseURL: releaseURL(tag: tag),
            ipaURLs: urls,
            ipaName: filename,
            ipaSize: size,
            sha256: sha
        )
    }

    static func mergeMacStoreMirror(_ release: ReleaseInfo, latestData: Data?) -> ReleaseInfo {
        guard let data = latestData,
              let meta = try? JSONDecoder().decode(DesktopStoreLatest.self, from: data),
              let tag = meta.version,
              isSHA(tag, length: 7...40),
              tag.caseInsensitiveCompare(release.tag) == .orderedSame,
              let rawURL = meta.downloadUrl,
              rawURL.hasPrefix("https://"),
              let mirrorURL = URL(string: rawURL) else {
            return release
        }
        if let arch = meta.arch, arch.caseInsensitiveCompare(macArch) != .orderedSame {
            return release
        }
        let filename = (meta.filename?.isEmpty == false ? meta.filename! : mirrorURL.lastPathComponent)
        guard isSafeMacAssetName(filename) else {
            return release
        }

        var merged = [mirrorURL]
        for existing in release.ipaURLs where existing != mirrorURL {
            merged.append(existing)
        }
        if let rawGH = meta.githubUrl, rawGH.hasPrefix("https://"),
           let ghURL = URL(string: rawGH), !merged.contains(ghURL) {
            merged.append(ghURL)
        }
        let mirrorSha = meta.sha256.flatMap { isSHA($0, length: 64...64) ? $0.lowercased() : nil }
        let mirrorSize = max(0, meta.size ?? 0)
        return ReleaseInfo(
            tag: release.tag,
            title: release.title,
            notes: release.notes,
            releaseURL: release.releaseURL,
            ipaURLs: merged,
            ipaName: release.ipaURLs.isEmpty ? filename : release.ipaName,
            ipaSize: release.ipaSize > 0 ? release.ipaSize : mirrorSize,
            sha256: release.sha256 ?? mirrorSha
        )
    }
#endif

    @available(macOS 12.0, *)
    private static func fetch(_ url: URL, timeout: TimeInterval = 5) async -> Data? {
        var request = URLRequest(url: url, timeoutInterval: timeout)
        request.setValue("AliceHub", forHTTPHeaderField: "User-Agent")
        request.setValue("application/vnd.github+json, application/json", forHTTPHeaderField: "Accept")
        guard let (data, response) = try? await URLSession.shared.data(for: request),
              (response as? HTTPURLResponse)?.statusCode == 200 else { return nil }
        return data
    }

    @available(macOS 12.0, *)
    static func checkForUpdate() async -> CheckResult {
        guard let commit = Bundle.main.object(forInfoDictionaryKey: "AliceHubGitCommit") as? String,
              isSHA(commit, length: 40...40) else { return .upToDate }

#if os(macOS) && !ALICEHUB_IOS_TESTS
        if let data = await fetch(URL(string: "\(api)/releases/latest")!),
           let parsed = parseGitHubRelease(data),
           let cmpURL = compareURL(commit: commit, tag: parsed.tag),
           let comparison = await fetch(cmpURL) {
            guard isBehind(comparison) else { return .upToDate }
            let mirrorData = await fetch(storeMacLatestURL, timeout: 3.5)
            return .updateAvailable(mergeMacStoreMirror(parsed, latestData: mirrorData))
        }

        if let storeData = await fetch(storeMacLatestURL, timeout: 5) {
            if let fromStore = parseMacStoreLatest(storeData, currentCommit: commit) {
                if let cmpURL = compareURL(commit: commit, tag: fromStore.tag),
                   let comparison = await fetch(cmpURL) {
                    return isBehind(comparison) ? .updateAvailable(fromStore) : .upToDate
                }
                return isMacStoreReleaseNewer(
                    storeData,
                    currentCommit: commit,
                    currentBuildTimestamp: currentBuildTimestamp
                ) ? .updateAvailable(fromStore) : .upToDate
            }
            return .upToDate
        }
        return .failed
#else
        let currentBuild = Int((Bundle.main.object(forInfoDictionaryKey: "CFBundleVersion") as? String) ?? "1") ?? 1

        if let data = await fetch(URL(string: "\(api)/releases/latest")!),
           let parsed = parseGitHubRelease(data),
           let cmpURL = compareURL(commit: commit, tag: parsed.tag),
           let comparison = await fetch(cmpURL) {
            guard isBehind(comparison) else { return .upToDate }
            let mirrorData = await fetch(storeAltSourceURL, timeout: 3.5)
            return .updateAvailable(mergeAltStoreMirror(parsed, sourceData: mirrorData))
        }

        if let storeData = await fetch(storeAltSourceURL, timeout: 5) {
            if let fromStore = parseAltStoreSource(storeData, currentCommit: commit, currentBuild: currentBuild) {
                return .updateAvailable(fromStore)
            }
            return .upToDate
        }
        return .failed
#endif
    }

    @available(macOS 12.0, *)
    static func latestRelease() async -> String? {
        if case .updateAvailable(let rel) = await checkForUpdate() {
            return rel.tag
        }
        return nil
    }
}
