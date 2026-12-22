import AppKit
import Combine

struct MacGame: Identifiable {
    let game: Game
    var id: String { MacPaths.identity(game.url) }
}

struct MacLaunchPlan {
    let executable: URL
    let arguments: [String]
    let environment: [String: String]
    let workingDirectory: URL

    init(game: Game, library: GameLibrary, root: URL, resources: URL, binaries: URL, saves: URL, errorFile: URL) throws {
        let info = try GameLibrary.launchInfo(game.url, bootEntry: library.bootEntry(for: game))
        executable = binaries.appendingPathComponent(info.engine.executable)
        let selectedFontPath: String? = info.engine == .legacySystem3 ? nil : library.customFontPath(for: game)
        var args = try GameLibrary.launchArguments(game.url, saves: saves,
             bootEntry: library.bootEntry(for: game), textEncoding: library.textEncoding(for: game),
             customFontPath: selectedFontPath)
        args.removeFirst()
        if info.engine == .legacySystem3, let index = args.firstIndex(of: "-savedir"), index + 1 < args.count {
            args[index + 1] = saves.path + "/"
        }
        arguments = args
        workingDirectory = game.url
        var env = ProcessInfo.processInfo.environment
        // Keep SDL from promoting the per-game agent to a separate Dock application.
        env["SDL_MAC_BACKGROUND_APP"] = "1"
        env["ALICEHUB_LAUNCHER_PID"] = String(ProcessInfo.processInfo.processIdentifier)
        env["ALICEHUB_MODIFIER_LABEL"] = hubText("修改器")
        env["ALICEHUB_GAME_SPEED"] = String(UserDefaults.standard.object(forKey: "modifier.speed." + game.id) as? Int ?? 100)
        for key in GameLibrary.GameUpscaler.allEnvironmentKeys {
            env.removeValue(forKey: key)
        }
        for (key, value) in library.upscalingConfig(for: game).environmentVariables {
            env[key] = value
        }
        if let targetFps = HubTargetFps.current().envValue {
            env[HubTargetFps.envKey] = targetFps
        } else {
            env.removeValue(forKey: HubTargetFps.envKey)
        }
        if (info.engine == .system4 || info.engine == .system3),
           let audioMixerEnv = HubAudioMixerStore.envValue(for: game.id) {
            env[HubAudioMixerStore.envKey] = audioMixerEnv
        } else {
            env.removeValue(forKey: HubAudioMixerStore.envKey)
        }
        env["ALICEHUB_ROOT"] = root.path
        env["ALICEHUB_DATA_DIR"] = root.path
        env["ALICEHUB_ASSET_DIR"] = resources.path
        env["ALICEHUB_GAME_DIR"] = game.url.path
        env["ALICEHUB_ERROR_FILE"] = errorFile.path
        env["XSYSTEM4_HOME"] = root.appendingPathComponent("xsystem4").path
        env["XSYSTEM4_CRASH_LOG_PATH"] = errorFile.deletingLastPathComponent().appendingPathComponent("crash.log").path
        env["ALICEHUB_GAMEPAD_JSON"] = GamepadProfiles().active(game.id).engineJSON()
        env["ALICEHUB_LONG_PRESS_CTRL"] = UserDefaults.standard.bool(forKey: "hub.longPressCtrl") ? "1" : "0"
        let modifierID = GameLibrary.catalogIDResolver?(game) ?? game.artworkKey ?? game.id
        env["XSYSTEM35_MODIFIER_GAME"] = modifierID
        env["XSYSTEM35_MODIFIER_LOCKS"] = String(UserDefaults.standard.integer(forKey: "modifier.s35.locks.\(modifierID)"))
        let activeFontID = CustomFontStore.computeFontID(for: selectedFontPath)
        let activeFontAdj = FontAdjustmentStore.load(for: game.id, fontID: activeFontID)
        for k in FontAdjustmentConfig.allEnvironmentKeys(prefix: "XSYS4") { env.removeValue(forKey: k) }
        for k in FontAdjustmentConfig.allEnvironmentKeys(prefix: "XSYS35") { env.removeValue(forKey: k) }
        if info.engine == .system4 {
            for (k, v) in activeFontAdj.environmentVariables(prefix: "XSYS4") { env[k] = v }
        } else if info.engine == .system3 {
            for (k, v) in activeFontAdj.environmentVariables(prefix: "XSYS35") { env[k] = v }
        }
        env["ALICEHUB_SYS3_MODIFIER_LOCKS"] = String(UserDefaults.standard.integer(forKey: "modifier.s3.locks.\(modifierID)"))
        env["XSYS4_MOD_GAME_KEY"] = game.id
        env["XSYS4_MOD_CONFIG_FILE"] = root.appendingPathComponent("xsystem4/GameConfigs").appendingPathComponent(library.saveDirectoryName(for: game)).appendingPathComponent("modifier_config.json").path
        env["XSYS4_DATA_DIR"] = resources.path
        env["ALICEHUB_SYSTEM3_DATA_DIR"] = resources.path
        for prefix in ["XSYSTEM4", "XSYSTEM35"] {
            env[prefix + "_FONT_GOTHIC"] = resources.appendingPathComponent("fonts/VL-Gothic-Regular.ttf").path
            env[prefix + "_FONT_MINCHO"] = resources.appendingPathComponent("fonts/HanaMinA.ttf").path
            env[prefix + "_FONT_FALLBACK"] = resources.appendingPathComponent("fonts/HanaMinA.ttf").path
        }
        env["XSYSTEM35_FONT_GOTHIC"] = resources.appendingPathComponent("fonts/MTLc3m.ttf").path
        env["XSYSTEM35_SOUNDFONT"] = resources.appendingPathComponent("soundfonts/TimGM6mb.sf2").path
        environment = env
    }
}

@MainActor final class MacLibrary: ObservableObject {
    let root: URL
    let library: GameLibrary
    @Published var games: [MacGame] = []
    @Published var selection: String?
    let sessions = MacGameSessions()
    var runningID: String? { sessions.entries.first?.id }
    @Published var error: String?
    @Published var lastStatus = ""
    private(set) var pendingUploads = 0
    var lastSyncError: String?
    @Published var favorites: Set<String>
    private var subscriptions = Set<AnyCancellable>()
    private var translationServers: [String: MacTranslationServer] = [:]

    init() {
        root = MacPaths.root
        favorites = Set(UserDefaults.standard.stringArray(forKey: "mac.favorites") ?? [])
        library = GameLibrary(documents: root, preloadSynchronously: false)
        library.objectWillChange.sink { [weak self] _ in self?.objectWillChange.send() }.store(in: &subscriptions)
        library.$games.sink { [weak self] incoming in self?.mergeGames(incoming) }.store(in: &subscriptions)
        library.$error.compactMap { $0 }.sink { [weak self] in self?.error = $0 }.store(in: &subscriptions)
        sessions.objectWillChange.sink { [weak self] _ in self?.objectWillChange.send() }.store(in: &subscriptions)
        sessions.$entries.sink { [weak self] entries in self?.library.macRunningGamePaths = Set(entries.map(\.id)) }.store(in: &subscriptions)
    }

    func mergeGames(_ incoming: [Game]) {
        // GameLibrary.scanGames already scans Games/ and legacy <engine>/games off-main on macOS.
        var seen = Set<String>()
        games = incoming.map(MacGame.init(game:)).filter { seen.insert($0.id).inserted }
            .sorted { $0.game.resolvedDisplayName.localizedStandardCompare($1.game.resolvedDisplayName) == .orderedAscending }
    }

    func refresh() { library.refreshAsync() }

    func chooseImport(folder: Bool) {
        guard !library.importing && runningID == nil else { return }
        let panel = NSOpenPanel()
        panel.title = folder ? macText("匯入遊戲資料夾", "Import game folder") : macText("匯入壓縮檔或光碟映像", "Import archive or disc image")
        panel.prompt = macText("匯入", "Import")
        panel.canChooseDirectories = folder
        panel.canChooseFiles = !folder
        panel.allowsMultipleSelection = false
        if panel.runModal() == .OK, let url = panel.url {
            if folder { library.importFolder(url) } else { library.importArchive(url) }
        }
    }

    func toggleFavorite(_ game: MacGame) {
        if !favorites.insert(game.id).inserted { favorites.remove(game.id) }
        UserDefaults.standard.set(Array(favorites), forKey: "mac.favorites")
    }

    func saves(for item: MacGame) -> URL {
        let game = item.game
        let bootEntry = library.bootEntry(for: game)
        let saveName = library.saveDirectoryName(for: game, bootEntry: bootEntry)
        return MacPaths.saves(game: game, name: saveName, bootEntry: bootEntry, root: root)
    }

    func saveSyncName(for item: MacGame) -> String {
        let game = item.game
        let bootEntry = library.bootEntry(for: game)
        let saveName = library.saveDirectoryName(for: game, bootEntry: bootEntry)
        return MacPaths.saveSyncName(game: game, name: saveName, bootEntry: bootEntry)
    }

    func reveal(_ url: URL, create: Bool = false) {
        do {
            if create { try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true) }
            NSWorkspace.shared.open(url)
        } catch { self.error = error.localizedDescription }
    }

    func launch(_ item: MacGame) {
        guard !library.importing && !library.launching && !HubTransferActivity.isActive else { return }
        let localSaves = saves(for: item)
        let savePath = MacPaths.identity(localSaves)
        let name = saveSyncName(for: item)
        let wdPre = WebDavSaveSync.loadConfig()
        let syncSaveKey: String? = (SaveSyncFolder.isConfigured || (wdPre.isAutoSyncActive && wdPre.shouldSync(game: name))) ? name.lowercased() : nil
        guard !sessions.entries.contains(where: { entry in
            entry.id == item.id ||
            entry.savePath == savePath ||
            (syncSaveKey != nil && entry.syncSaveKey == syncSaveKey)
        }) else {
            error = macText("此遊戲或共用同一存檔的遊戲已在執行中。", "This game or another game sharing its saves is already running."); return
        }
        library.launching = true
        SaveSyncFolder.enqueue { [weak self] in
            do {
                try FileManager.default.createDirectory(at: localSaves, withIntermediateDirectories: true)
                _ = try SaveSyncFolder.sync(game: name, localDirectory: localSaves)
                let wdCfg = WebDavSaveSync.loadConfig()
                if wdCfg.isAutoSyncActive && wdCfg.shouldSync(game: name) {
                    do { _ = try WebDavSaveSync.sync(game: name, mode: .twoWay, localDirectory: localSaves, configOverride: wdCfg) }
                    catch { print("WebDAV launch sync failed: \(error.localizedDescription)") }
                }
                DispatchQueue.main.async { self?.launchReady(item) }
            } catch { DispatchQueue.main.async { self?.library.launching = false; self?.error = error.localizedDescription } }
        }
    }

    private func launchReady(_ item: MacGame) {
        do {
            guard let resources = Bundle.main.resourceURL, let appExe = Bundle.main.executableURL else { throw LibraryError.resourcePath }
            let logs = root.appendingPathComponent("Logs").appendingPathComponent(item.game.engine.executable).appendingPathComponent(item.game.name)
            let saves = saves(for: item)
            for directory in [logs, saves, root.appendingPathComponent("xsystem4")] {
                try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
            }
            let errorFile = logs.appendingPathComponent("launch-error.txt")
            try Data().write(to: errorFile, options: .atomic)
            let plan = try MacLaunchPlan(game: item.game, library: library, root: root, resources: resources,
                                        binaries: appExe.deletingLastPathComponent(), saves: saves, errorFile: errorFile)
            guard FileManager.default.isExecutableFile(atPath: plan.executable.path) else { throw LibraryError.resourcePath }
            let configuration = URL(fileURLWithPath: plan.environment["XSYS4_MOD_CONFIG_FILE"]!)
            try FileManager.default.createDirectory(at: configuration.deletingLastPathComponent(), withIntermediateDirectories: true)
            let legacyConfiguration = root.appendingPathComponent("xsystem4/modifier_config.json")
            if !FileManager.default.fileExists(atPath: configuration.path), FileManager.default.fileExists(atPath: legacyConfiguration.path) { try FileManager.default.copyItem(at: legacyConfiguration, to: configuration) }
            var settings = ((try? Data(contentsOf: configuration)).flatMap { try? JSONSerialization.jsonObject(with: $0) as? [String: Any] }) ?? [:]
            for (scale, key) in [(GameDisplayScale.font, "game_font_scale_pct"), (.scrollbar, "game_scrollbar_scale_pct")] {
                var values = settings[key] as? [String: Int] ?? [:]
                values[item.game.id] = scale.percent(for: item.game.id); settings[key] = values
            }
            try JSONSerialization.data(withJSONObject: settings, options: .sortedKeys).write(to: configuration, options: .atomic)
            let log = logs.appendingPathComponent("engine.log")
            try Data().write(to: log, options: .atomic)
            let handle = try FileHandle(forWritingTo: log)
            let child = Process()
            let title = gameTitle(item.game)
            child.executableURL = try MacGameBundle.prepare(engine: plan.executable, game: item.game, title: title, root: root, resources: resources)
            child.arguments = plan.arguments
            let visibilityDirectory = root.appendingPathComponent("Runtime.noindex/Visibility/" + UUID().uuidString)
            try FileManager.default.createDirectory(at: visibilityDirectory, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
            var environment = plan.environment
            environment["ALICEHUB_VISIBILITY_DIR"] = visibilityDirectory.path
            environment.removeValue(forKey: "ALICEHUB_TRANSLATION_PIPE")
            environment.removeValue(forKey: "ALICEHUB_TRANSLATION_MODE")
            let aiConfig = AiTranslateConfig.load()
            let translationServer = aiConfig.enabled ? MacTranslationServer(config: aiConfig) : nil
            if let translationServer {
                environment["ALICEHUB_TRANSLATION_PIPE"] = translationServer.socketPath
                environment["ALICEHUB_TRANSLATION_MODE"] = translationServer.mode
                translationServers[item.id] = translationServer
            }
            child.environment = environment
            child.currentDirectoryURL = plan.workingDirectory
            child.standardOutput = handle
            child.standardError = handle
            let saveName = saveSyncName(for: item)
            let wdLaunch = WebDavSaveSync.loadConfig()
            let syncSaveKey: String? = (SaveSyncFolder.isConfigured || (wdLaunch.isAutoSyncActive && wdLaunch.shouldSync(game: saveName))) ? saveName.lowercased() : nil
            try sessions.start(id: item.id, name: title, savePath: MacPaths.identity(saves), syncSaveKey: syncSaveKey, process: child, output: handle, visibilityDirectory: visibilityDirectory) { [weak self] child in
                    guard let self else { return }
                    self.translationServers.removeValue(forKey: item.id)?.stop()
                    let transfer = UUID(); HubTransferActivity.setActive(true, token: transfer)
                    self.pendingUploads += 1
                    SaveSyncFolder.enqueue {
                        var failure: String?
                        do { _ = try SaveSyncFolder.sync(game: saveName, mode: .uploadOnly, localDirectory: saves) }
                        catch { failure = error.localizedDescription }
                        let wdCfg = WebDavSaveSync.loadConfig()
                        if wdCfg.isAutoSyncActive && wdCfg.shouldSync(game: saveName) {
                            do { _ = try WebDavSaveSync.sync(game: saveName, mode: .uploadOnly, localDirectory: saves, configOverride: wdCfg) }
                            catch { if failure == nil { failure = error.localizedDescription } }
                        }
                        let result = failure
                        DispatchQueue.main.async {
                            if let result { self.lastSyncError = result; self.error = result }
                            self.pendingUploads -= 1
                            HubTransferActivity.setActive(false, token: transfer)
                        }
                    }
                    let detail = (try? String(contentsOf: errorFile, encoding: .utf8))?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
                    let intentionalStop = self.sessions.consumeIntentionalStop(child)
                    self.lastStatus = macText("遊戲已結束", "Game finished")
                    if !intentionalStop {
                        if child.terminationStatus != 0 && child.terminationReason != .uncaughtSignal {
                            self.error = detail.isEmpty ? macText("引擎結束代碼：", "Engine exit code: ") + String(child.terminationStatus) + "\n" + log.path : detail
                        } else if child.terminationReason == .uncaughtSignal && child.terminationStatus != SIGTERM {
                            self.error = macText("引擎意外結束，請查看執行記錄。", "The engine stopped unexpectedly. Please check the logs.") + "\n" + log.path
                        }
                    }
            }
            library.launching = false
            lastStatus = macText("遊戲執行中", "Game running")
        } catch {
            translationServers.removeValue(forKey: item.id)?.stop()
            library.launching = false; self.error = error.localizedDescription
        }
    }

    func stop() { sessions.stopAll() }
    func forceStop() { sessions.forceStopAll() }
    func stop(_ id: String) { sessions.stop(id) }
    var isRunning: Bool { !sessions.entries.isEmpty }
    private func gameTitle(_ game: Game) -> String { game.resolvedDisplayName }
}
