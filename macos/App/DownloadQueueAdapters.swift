import Foundation

struct DownloadRequest: Codable {
    enum Kind: String, Codable { case game, patch, mod }
    let kind: Kind
    var game: OnlineGame?
    var manifest: OnlineGameManifest?
    var patch: UncensoredPatchManifest?
    var directory: URL?
    var descriptor: ModGameDescriptor?
    var steps: [ModReleaseEntry]?
}

extension DownloadQueue {
    private static let transferToken = UUID()
    static let shared = DownloadQueue(store: MacPaths.root.appendingPathComponent("Downloads/queue.json"))
    func containsTarget(_ url: URL) -> Bool { contains(Self.patchKey(url)) || contains(Self.modKey(url)) }
    static func gameKey(_ game: OnlineGame) -> String { "game:" + game.id }
    static func patchKey(_ url: URL) -> String { "patch:" + MacPaths.identity(url) }
    static func modKey(_ url: URL) -> String { "mod:" + MacPaths.identity(url) }
    func configure(library: GameLibrary, isGameRunning: @escaping () -> Bool = { false }) {
        canStart = { OnlineInstall.enabled && !isGameRunning() && !library.importing && !library.launching && !HubTransferActivity.isActive }
        activeChanged = { HubTransferActivity.setActive($0, token: Self.transferToken) }
        didFinish = { library.refresh() }
        restore(normalizeKey: { key in
            for prefix in ["patch:", "mod:"] where key.hasPrefix(prefix) {
                return prefix + MacPaths.identity(URL(fileURLWithPath: String(key.dropFirst(prefix.count))))
            }
            return key
        }) { self.worker(for: $0, library: library) }
    }
    func addGame(_ game: OnlineGame, manifest: OnlineGameManifest, library: GameLibrary) {
        add(DownloadRequest(kind: .game, game: game, manifest: manifest), key: Self.gameKey(game), title: game.displayTitle(in: .current), library: library)
    }
    func addPatch(_ manifest: UncensoredPatchManifest, to directory: URL, library: GameLibrary) {
        add(DownloadRequest(kind: .patch, patch: manifest, directory: directory), key: Self.patchKey(directory), title: directory.lastPathComponent + " · " + hubText("无码补丁"), library: library)
    }
    func addMod(_ steps: [ModReleaseEntry], to directory: URL, descriptor: ModGameDescriptor) {
        guard descriptor.supportsOnlineMod, !steps.isEmpty else { return }
        let request = DownloadRequest(kind: .mod, directory: directory, descriptor: descriptor, steps: steps)
        guard let data = try? JSONEncoder().encode(request), let worker = worker(for: data, library: nil) else { return }
        enqueue(key: Self.modKey(directory), title: directory.lastPathComponent + " · " + (descriptor.isCnPatch ? hubText("汉化补丁") : "MOD"), payload: data, worker: worker)
    }
    private func add(_ request: DownloadRequest, key: String, title: String, library: GameLibrary) {
        guard let data = try? JSONEncoder().encode(request), let worker = worker(for: data, library: library) else { return }
        enqueue(key: key, title: title, payload: data, worker: worker)
    }
    private func worker(for data: Data, library: GameLibrary?) -> Worker? {
        guard let request = try? JSONDecoder().decode(DownloadRequest.self, from: data) else { return nil }
        switch request.kind {
        case .game:
            guard let game = request.game, let manifest = request.manifest, let library else { return nil }
            let model = OnlineGameDownloadModel()
            return Worker(start: { model.start(game, manifest: manifest, library: library) }, cancel: { model.cancel() }, snapshot: {
                Snapshot(running: model.running, succeeded: model.succeeded, failure: model.failure, detail: model.progressText,
                         fraction: model.total > 0 ? Double(model.completed) / Double(model.total) : nil, completedBytes: model.completed, totalBytes: model.total)
            })
        case .patch:
            guard let manifest = request.patch, let directory = request.directory else { return nil }
            let model = UncensoredPatchInstaller()
            return Worker(start: { model.install(manifest, to: directory) }, cancel: { model.cancel() }, snapshot: {
                Snapshot(running: model.isRunning, succeeded: model.succeeded, failure: model.failure, detail: model.progressText, fraction: model.fraction, completedBytes: model.completedBytes, totalBytes: model.totalBytes)
            })
        case .mod:
            guard let steps = request.steps, let descriptor = request.descriptor, descriptor.supportsOnlineMod, let directory = request.directory else { return nil }
            let model = ModInstaller()
            return Worker(start: { model.installOnlinePlan(steps, to: directory, descriptor: descriptor) }, cancel: { model.cancel() }, snapshot: {
                Snapshot(running: model.isRunning, succeeded: model.succeeded, failure: model.failure, detail: model.progressText, fraction: model.fraction, completedBytes: model.completedBytes, totalBytes: model.totalBytes)
            })
        }
    }
}
