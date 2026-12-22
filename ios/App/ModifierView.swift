import SwiftUI
#if os(iOS)
import UIKit
#elseif os(macOS)
import AppKit
#endif

private struct QuickSaveThumbnailView: View {
    let path: String?
    let timestampMs: Int64
    let slot: Int
    let exists: Bool
    @HubLocalizedText private var localized
#if os(iOS)
    @State private var image: UIImage?
#elseif os(macOS)
    @State private var image: NSImage?
#endif

    private var loadID: String {
        "\(exists ? 1 : 0)-\(path ?? "")-\(timestampMs)"
    }

    var body: some View {
        ZStack {
            RoundedRectangle(cornerRadius: 6, style: .continuous)
                .fill(Color.secondary.opacity(0.14))
            if let image {
#if os(iOS)
                Image(uiImage: image)
                    .resizable()
                    .scaledToFill()
                    .frame(width: 88, height: 52)
                    .clipped()
#elseif os(macOS)
                Image(nsImage: image)
                    .resizable()
                    .scaledToFill()
                    .frame(width: 88, height: 52)
                    .clipped()
#endif
            } else {
                Text(exists ? "#\(slot)" : localized("空"))
                    .font(.caption2.weight(.semibold))
                    .foregroundColor(.secondary)
                    .monospacedDigit()
            }
        }
        .frame(width: 88, height: 52)
        .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
        .overlay(
            RoundedRectangle(cornerRadius: 6, style: .continuous)
                .stroke(Color.secondary.opacity(0.22), lineWidth: 0.5)
        )
        .task(id: loadID) {
            guard exists, let path, !path.isEmpty else {
                image = nil
                return
            }
            let loaded = await Task.detached(priority: .utility) {
#if os(iOS)
                UIImage(contentsOfFile: path)
#elseif os(macOS)
                NSImage(contentsOfFile: path)
#endif
            }.value
            guard !Task.isCancelled else { return }
            image = loaded
        }
    }
}

#if os(iOS)
private struct SharedScreenshotItem: Identifiable {
    let id = UUID()
    let url: URL
}

private struct ScreenshotShareSheet: UIViewControllerRepresentable {
    let url: URL

    func makeUIViewController(context: Context) -> UIActivityViewController {
        UIActivityViewController(activityItems: [url], applicationActivities: nil)
    }

    func updateUIViewController(_ uiViewController: UIActivityViewController, context: Context) {}
}
#endif

private struct PendingModifierConfirmation {
    let title: String
    let message: String
    let confirmTitle: String?
    let perform: () -> Void

    init(title: String, message: String, confirmTitle: String? = nil, perform: @escaping () -> Void) {
        self.title = title
        self.message = message
        self.confirmTitle = confirmTitle
        self.perform = perform
    }
}

struct ModifierView: View {
    let dismiss: () -> Void
    let dismissForClose: () -> Void
    let editScale: (String, GameDisplayScale) -> Void
    @HubLocalizedText private var localized
    private let engine: ModifierEngine
    private let system4Game: ModifierGame?
    @State private var mask: Int32 = 0
    @State private var code = ""
    @State private var status: String?
    @State private var live: [String: Any] = [:]
    @State private var refreshID = 0
    @State private var pendingConfirmation: PendingModifierConfirmation?
#if !os(macOS)
    @State private var gameSpeedPct = ModifierBridge.defaultSpeedPct
    @State private var ctrlSkip = false
#endif
    @State private var audioMixer = AudioMixerState()
    @State private var upscalerMode: GameUpscaling.Mode = .standard
    @State private var quickSaveList = QuickSaveList.unsupported
    @State private var quickSaveBusy = false
    @State private var quickSaveStatus: String?
    @State private var quickSaveIsError = false
    @State private var menuSectionOrder: [String] = ModifierMenuOrderStore.load()
    @State private var aiTranslateEnabled: Bool = AiTranslateConfig.load().enabled
#if os(iOS)
    @State private var screenshotBusy = false
    @State private var screenshotStatus: String?
    @State private var screenshotIsError = false
    @State private var lastScreenshotURL: URL?
    @State private var shareScreenshotItem: SharedScreenshotItem?
    @State private var screenshotOverlayEnabled = ModifierBridge.isScreenshotOverlayEnabled()
    @AppStorage(HubScreenAwake.storageKey) private var keepScreenOn = true
#endif

    private static let quickSaveDateFormatter: DateFormatter = {
        let formatter = DateFormatter()
        formatter.dateFormat = "yyyy-MM-dd HH:mm:ss"
        return formatter
    }()

    init(dismiss: @escaping () -> Void, dismissForClose: (() -> Void)? = nil, editScale: @escaping (String, GameDisplayScale) -> Void) {
        self.dismiss = dismiss
        self.dismissForClose = dismissForClose ?? dismiss
        self.editScale = editScale
        if let snapshot = ModifierBridge.system35LiveState() {
            engine = .system35
            system4Game = nil
            _live = State(initialValue: ModifierBridge.parse(snapshot))
        } else if let snapshot = ModifierBridge.system3LiveState() {
            engine = .system3
            system4Game = nil
            _live = State(initialValue: ModifierBridge.parse(snapshot))
        } else {
            engine = .system4
            system4Game = ModifierBridge.currentGame()
            _live = State(initialValue: [:])
        }
        if let gameID = ModifierBridge.displayScaleGame ?? ModifierBridge.activeGameID, !gameID.isEmpty {
            _upscalerMode = State(initialValue: GameUpscaling.load(for: gameID).mode)
        }
    }

    private var system35Panel: System35ModifierPanel? {
        guard engine == .system35, let id = live["game"] as? String else { return nil }
        return ModifierGamePanel.system35Panels.first { $0.game.id == id }
    }

    private var system3Panel: System35ModifierPanel? {
        guard engine == .system3 else { return nil }
        let id = (live["game"] as? String).flatMap { $0.isEmpty ? nil : $0 } ?? ModifierBridge.system3CurrentGameID()
        return ModifierGamePanel.system3Panels.first { $0.game.id == id }
    }

    private var game: ModifierGame? {
        switch engine {
        case .system35: return system35Panel?.game
        case .system3: return system3Panel?.game
        case .system4: return system4Game
        }
    }

#if os(iOS)
    private var touchGuideEngine: TouchGuideEngine {
        switch engine {
        case .system35: return .system35
        case .system3: return .legacySystem3
        case .system4: return .system4
        }
    }
#endif

    var body: some View {
        NavigationView {
            Form {
                Section {
                    HubSectionHeader(title: "局内修改器", subtitle: game.map { localized($0.name) } ?? localized("当前游戏"), symbol: "slider.horizontal.3")
                }.listRowBackground(HubTheme.surface)
                ForEach(menuSectionOrder, id: \.self) { sectionID in
                    menuSectionView(for: sectionID)
                }
            }
            .modifier(HubListStyle())
            .navigationTitle(game.map { localized($0.name) } ?? localized("修改器"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("完成", action: dismiss) } }
        }
        .navigationViewStyle(.stack)
        .modifier(HubAppearanceModifier())
        .alert(
            pendingConfirmation?.title ?? "",
            isPresented: Binding(get: { pendingConfirmation != nil }, set: { if !$0 { pendingConfirmation = nil } }),
            presenting: pendingConfirmation
        ) { item in
            Button(item.confirmTitle ?? localized("确认执行"), role: .destructive) { item.perform() }
            Button("取消", role: .cancel) {}
        } message: { item in
            Text(item.message)
        }
        .task {
            await loadAuxModifierState()
        }
        .onReceive(NotificationCenter.default.publisher(for: GameUpscaling.didChangeNotification)) { note in
            if let gameID = ModifierBridge.displayScaleGame ?? ModifierBridge.activeGameID, !gameID.isEmpty {
                if let changedGameID = note.userInfo?["gameID"] as? String, changedGameID != gameID {
                    return
                }
                let loaded = GameUpscaling.load(for: gameID).mode
                if loaded != upscalerMode {
                    upscalerMode = loaded
                }
            }
        }
        .task(id: refreshID) {
#if !os(macOS)
            if engine == .system4 || engine == .system35 {
                let isS35 = engine == .system35
                gameSpeedPct = ModifierBridge.gameSpeed(system35: isS35)
                ctrlSkip = ModifierBridge.ctrlSkip(system35: isS35)
            }
#endif
            switch engine {
            case .system35:
                mask = xsystem35_modifier_get_locks()
            case .system3:
                if let game { mask = ModifierBridge.system3LockMask(gameID: game.id) }
            case .system4:
                if let lockGame = game?.lockGame {
                    mask = ModifierBridge.lockMask(lockGame)
                } else if let game {
                    mask = ModifierBridge.lockMask(gameID: game.id)
                }
            }
            if engine != .system4 || game != nil {
                await ModifierBridge.observeLiveState(engine: engine) { live = $0 }
            }
        }
    }

    @ViewBuilder
    private func menuSectionView(for id: String) -> some View {
        switch id {
        case "speedAndSkip":
#if !os(macOS)
            if engine == .system4 || engine == .system35 {
                speedAndSkipSection
            }
#endif
        case "quickSave":
            if engine == .system4 && quickSaveList.supported { quickSaveSection }
        case "restart":
            Section {
                Button(role: .destructive) {
                    pendingConfirmation = PendingModifierConfirmation(
                        title: localized("快速重启游戏"),
                        message: localized("要重新开始当前游戏吗？未保存的进度将会丢失。"),
                        perform: {
                            ModifierBridge.restartGame(engine: engine)
                            dismiss()
                        }
                    )
                } label: {
                    Label("快速重启游戏", systemImage: "arrow.counterclockwise")
                }
                .disabled(quickSaveBusy)
            }
        case "audioMixer":
            if audioMixer.supported { audioMixerSection }
        case "actions":
            Section {
#if os(iOS)
                Button {
                    performCleanScreenshot()
                } label: {
                    HStack {
                        Label("一键纯净截图", systemImage: "camera.fill")
                        if screenshotBusy {
                            Spacer()
                            ProgressView().controlSize(.small)
                        }
                    }
                }
                .disabled(screenshotBusy)
                if let screenshotStatus {
                    Text(screenshotStatus)
                        .font(.footnote)
                        .foregroundColor(screenshotIsError ? .red : .secondary)
                }
                if let screenshotURL = lastScreenshotURL, FileManager.default.fileExists(atPath: screenshotURL.path) {
                    Button {
                        shareScreenshotItem = SharedScreenshotItem(url: screenshotURL)
                    } label: {
                        Label("分享截图", systemImage: "square.and.arrow.up")
                    }
                    .sheet(item: $shareScreenshotItem) { item in
                        ScreenshotShareSheet(url: item.url)
                    }
                }
                Toggle(isOn: Binding(
                    get: { screenshotOverlayEnabled },
                    set: { enabled in
                        screenshotOverlayEnabled = enabled
                        ModifierBridge.setScreenshotOverlayEnabled(enabled)
                    }
                )) {
                    Label("纯净截图悬浮窗", systemImage: "camera.viewfinder")
                }
                Toggle(isOn: Binding(
                    get: { keepScreenOn },
                    set: { enabled in
                        keepScreenOn = enabled
                        HubScreenAwake.applyEnabled(enabled)
                    }
                )) {
                    Label("屏幕常亮", systemImage: "sun.max")
                }
                NavigationLink {
                    TouchControlsGuideView(initialEngine: touchGuideEngine)
                } label: {
                    Label("触屏操作说明", systemImage: "hand.tap")
                }
#endif
                Button(role: .destructive) {
                    pendingConfirmation = PendingModifierConfirmation(
                        title: localized("快速关闭游戏"),
                        message: localized("要关闭当前游戏吗？未保存的进度将会丢失。"),
                        perform: {
                            ModifierBridge.closeGame(engine: engine)
                            dismissForClose()
                        }
                    )
                } label: {
                    Label("快速关闭游戏", systemImage: "xmark.circle")
                }
                NavigationLink {
                    ModifierMenuOrderView(order: $menuSectionOrder)
                } label: {
                    Label("调整菜单顺序", systemImage: "arrow.up.arrow.down")
                }
            } header: { Text("操作") }
        case "display":
            if (engine == .system4 || engine == .system35), let gameID = ModifierBridge.displayScaleGame {
                Section {
                    GameDisplayScaleRows(gameID: gameID, includeScrollbar: engine == .system4) { scale in editScale(gameID, scale) }
                    NavigationLink {
                        FontAdjustmentEditorView(gameID: gameID, fontID: ModifierBridge.activeFontID)
                    } label: {
                        Label("排版微调", systemImage: "textformat.size.larger")
                    }
                    upscalerPicker(for: gameID)
                } header: { Text("显示") }
            }
        case "aiTranslate":
            Section {
                Toggle("启用 AI 实时翻译", isOn: Binding(
                    get: { aiTranslateEnabled },
                    set: { enabled in
                        aiTranslateEnabled = enabled
                        var cfg = AiTranslateConfig.load()
                        cfg.enabled = enabled
                        cfg.save()
                        ModifierBridge.configureAiTranslation(for: engine, active: true)
                    }
                ))
                NavigationLink {
                    AiTranslateSettingsView {
                        aiTranslateEnabled = AiTranslateConfig.load().enabled
                        ModifierBridge.configureAiTranslation(for: engine, active: true)
                    }
                } label: {
                    Label("翻译设置", systemImage: "globe")
                }
            } header: { Text("AI 实时翻译") }
        case "modifier":
            if let game {
                if game.id == "rance10" { streamerSection }
                if game.supportsCheatCodes { cheatCodeSection }
                if game.id == "rance10" { rance10Panels }
                if game.id == "dohnadohna" { dohnaBattleSection }
                if ["evenicle", "eveniclerance", "eveniclegaiden"].contains(game.id) { eveniclePanels }
                if let panel = ModifierGamePanel.all.first(where: { $0.game.id == game.id }) { gamePanels(panel) }
                if let s35 = system35Panel { system35Section(s35) }
                if let s3 = system3Panel { system3Section(s3) }
                if !game.locks.isEmpty { lockSection(game) }
                if !game.cheats.isEmpty { cheatSection(game) }
            } else {
                Section { Text("当前游戏暂不支持修改器。").foregroundColor(.secondary) }
            }
        case "live":
            if ["dohnadohna", "evenicle", "eveniclerance", "eveniclegaiden"].contains(game?.id ?? "") { liveSection }
        default:
            EmptyView()
        }
    }

#if !os(macOS)
    private var speedAndSkipSection: some View {
        let isS35 = engine == .system35
        return Section {
            Toggle(localized("Ctrl 快进"), isOn: Binding(
                get: { ctrlSkip },
                set: { enabled in
                    ctrlSkip = enabled
                    ModifierBridge.setCtrlSkip(enabled, system35: isS35)
                }
            ))
            VStack(alignment: .leading, spacing: 8) {
                HStack {
                    Text("游戏倍速")
                    Spacer()
                    Text(String(format: "%.2f×", Double(gameSpeedPct) / 100.0))
                        .foregroundColor(.secondary)
                        .monospacedDigit()
                }
                Slider(
                    value: Binding(
                        get: { Double(gameSpeedPct) },
                        set: { applySpeed(Int($0.rounded()), system35: isS35) }
                    ),
                    in: Double(ModifierBridge.minSpeedPct)...Double(ModifierBridge.maxSpeedPct),
                    step: 5
                )
                HStack(spacing: 6) {
                    ForEach([50, 100, 150, 200, 300, 500], id: \.self) { preset in
                        Button(String(format: "%.1f×", Double(preset) / 100.0)) {
                            applySpeed(preset, system35: isS35)
                        }
                        .font(.caption.weight(.semibold))
                        .buttonStyle(.bordered)
                        .tint(gameSpeedPct == preset ? HubTheme.primary : .secondary)
                    }
                }
            }
            .padding(.vertical, 4)
        } header: { Text("速度与快进") }
    }

    private func applySpeed(_ speed: Int, system35: Bool) {
        let clamped = ModifierBridge.clampedSpeed(speed)
        gameSpeedPct = clamped
        ModifierBridge.setGameSpeed(clamped, system35: system35)
        if let key = ModifierBridge.activeGameID ?? game?.id {
            ModifierBridge.saveSpeed(clamped, for: key)
        }
    }
#endif

    @MainActor
    private func loadAuxModifierState() async {
#if os(iOS)
        screenshotOverlayEnabled = ModifierBridge.isScreenshotOverlayEnabled()
#endif
        if let gameID = ModifierBridge.displayScaleGame ?? ModifierBridge.activeGameID, !gameID.isEmpty {
            upscalerMode = GameUpscaling.load(for: gameID).mode
        }
        if engine == .system4 || engine == .system35 {
            audioMixer = await ModifierBridge.audioMixerStateAsync(isSystem35: engine == .system35)
        } else {
            audioMixer = AudioMixerState()
        }
        if engine == .system4 {
            quickSaveList = await ModifierBridge.quickSaveListAsync()
        } else {
            quickSaveList = .unsupported
        }
    }

    private func upscalerPicker(for gameID: String) -> some View {
        Picker(selection: Binding(
            get: { upscalerMode },
            set: { nextMode in
                guard nextMode != upscalerMode else { return }
                upscalerMode = nextMode
                let currentCfg = GameUpscaling.load(for: gameID)
                let updatedCfg = currentCfg.mode == nextMode ? currentCfg : .defaults(for: nextMode)
                GameUpscaling.save(updatedCfg, for: gameID)
                ModifierBridge.reloadUpscaler(for: gameID, engine: engine)
            }
        )) {
            ForEach(GameUpscaling.Mode.allCases) { mode in
                Text(localized(mode.labelKey)).tag(mode)
            }
        } label: {
            Label("画面超分", systemImage: "sparkles")
        }
    }

    private var displayedQuickSaveSlots: [QuickSaveSlot] {
        if !quickSaveList.slots.isEmpty { return quickSaveList.slots }
        let count = max(0, quickSaveList.maxSlots)
        guard count > 0 else { return [] }
        return (1...count).map {
            QuickSaveSlot(slot: $0, exists: false, compatible: false, timestampMs: 0, sizeBytes: 0, thumbnailPath: nil)
        }
    }

    private var quickSaveSection: some View {
        Section {
            if quickSaveBusy {
                HStack(spacing: 8) {
                    ProgressView().controlSize(.small)
                    Text(quickSaveStatus ?? localized("处理中…"))
                        .font(.footnote)
                        .foregroundColor(.secondary)
                }
            } else if let quickSaveStatus {
                Text(quickSaveStatus)
                    .font(.footnote)
                    .foregroundColor(quickSaveIsError ? .red : .secondary)
            }
            ForEach(displayedQuickSaveSlots) { slot in
                HStack(alignment: .center, spacing: 10) {
                    QuickSaveThumbnailView(
                        path: slot.thumbnailPath,
                        timestampMs: slot.timestampMs,
                        slot: slot.slot,
                        exists: slot.exists
                    )
                    VStack(alignment: .leading, spacing: 6) {
                        HStack(alignment: .firstTextBaseline, spacing: 8) {
                            Text(localized("槽位 %lld", slot.slot))
                                .font(.subheadline.weight(.semibold))
                            Spacer()
                            Text(quickSaveSlotSubtitle(slot))
                                .font(.caption)
                                .foregroundColor(slot.exists && !slot.compatible ? .orange : .secondary)
                                .monospacedDigit()
                        }
                        HStack(spacing: 8) {
                            Button(localized("保存")) {
                                performQuickSave(slot: slot.slot)
                            }
                            .buttonStyle(.borderedProminent)
                            .controlSize(.small)
                            .disabled(quickSaveBusy)

                            Button(localized("读取")) {
                                performQuickLoad(slot: slot.slot)
                            }
                            .buttonStyle(.bordered)
                            .controlSize(.small)
                            .disabled(quickSaveBusy || !slot.exists || !slot.compatible)

                            Spacer()

                            if slot.exists {
                                Button(role: .destructive) {
                                    requestConfirmation(
                                        title: localized("确认删除即时存档"),
                                        message: localized("确定要删除槽位 %lld 的即时存档吗？此操作无法撤销。", slot.slot),
                                        confirmTitle: localized("删除")
                                    ) {
                                        performQuickSaveDelete(slot: slot.slot)
                                    }
                                } label: {
                                    Image(systemName: "trash")
                                }
                                .buttonStyle(.bordered)
                                .controlSize(.small)
                                .disabled(quickSaveBusy)
                                .accessibilityLabel(localized("删除"))
                            }
                        }
                    }
                }
                .padding(.vertical, 2)
            }
        } header: {
            Text("即时存档")
        } footer: {
            Text("即时保存或恢复当前进度、画面与背景音乐（10 个独立槽位，不影响游戏自带存档）")
        }
    }

    private func quickSaveSlotSubtitle(_ slot: QuickSaveSlot) -> String {
        if !slot.exists { return localized("尚未保存") }
        if !slot.compatible { return localized("版本不匹配（不可读取）") }
        if slot.timestampMs > 0 {
            return Self.quickSaveDateFormatter.string(from: Date(timeIntervalSince1970: TimeInterval(slot.timestampMs) / 1000.0))
        }
        return localized("已保存")
    }

    private func quickSaveErrorMessage(_ error: String?) -> String {
        switch error {
        case "movie_playing": return localized("视频播放期间无法即时存档")
        case "ain_mismatch": return localized("该存档与当前游戏版本不匹配")
        case "slot_empty": return localized("该槽位为空")
        case "timeout": return localized("游戏正忙，请稍后重试")
        case "busy": return localized("操作进行中，请稍候")
        case "unsupported": return localized("当前引擎暂不支持即时存档")
        case "no_save_dir": return localized("未找到存档目录")
        case "not_ready": return localized("游戏尚未就绪，请稍后重试")
        case "vm_stopped": return localized("游戏已退出")
        default: return localized("操作失败（%@）", error ?? localized("未知错误"))
        }
    }

    private func performQuickSave(slot: Int) {
        guard !quickSaveBusy else { return }
        quickSaveBusy = true
        quickSaveIsError = false
        quickSaveStatus = localized("正在保存到槽位 %lld…", slot)
        Task { @MainActor in
            let result = await ModifierBridge.quickSave(slot: slot)
            if result.ok {
                quickSaveStatus = localized("已保存到槽位 %lld", slot)
                quickSaveIsError = false
                quickSaveList = await ModifierBridge.quickSaveListAsync()
            } else {
                quickSaveStatus = quickSaveErrorMessage(result.error)
                quickSaveIsError = true
            }
            quickSaveBusy = false
        }
    }

    private func performQuickLoad(slot: Int) {
        guard !quickSaveBusy else { return }
        quickSaveBusy = true
        quickSaveIsError = false
        quickSaveStatus = localized("正在读取槽位 %lld…", slot)
        Task { @MainActor in
            let result = await ModifierBridge.quickLoad(slot: slot)
            if result.ok {
                quickSaveStatus = localized("已读取槽位 %lld", slot)
                quickSaveIsError = false
                refreshID += 1
            } else {
                quickSaveStatus = quickSaveErrorMessage(result.error)
                quickSaveIsError = true
            }
            quickSaveBusy = false
        }
    }

    private func performQuickSaveDelete(slot: Int) {
        guard !quickSaveBusy else { return }
        quickSaveBusy = true
        quickSaveIsError = false
        quickSaveStatus = localized("正在删除槽位 %lld…", slot)
        Task { @MainActor in
            let result = await ModifierBridge.deleteQuickSaveAsync(slot: slot)
            if result.ok {
                quickSaveStatus = localized("已清空槽位 %lld", slot)
                quickSaveIsError = false
                quickSaveList = await ModifierBridge.quickSaveListAsync()
            } else {
                quickSaveStatus = quickSaveErrorMessage(result.error)
                quickSaveIsError = true
            }
            quickSaveBusy = false
        }
    }

#if os(iOS)
    private var screenshotGameTitle: String {
        if let activeID = ModifierBridge.activeGameID, !activeID.isEmpty {
            return URL(fileURLWithPath: activeID).lastPathComponent
        }
        if let name = game?.name, !name.isEmpty {
            return name
        }
        return "Game"
    }

    private func screenshotErrorMessage(_ error: String?) -> String {
        switch error {
        case "timeout": return localized("游戏正忙，请稍后重试")
        case "busy": return localized("操作进行中，请稍候")
        case "vm_stopped": return localized("游戏已退出")
        case "no_dir", "mkdir_failed": return localized("无法创建截图目录")
        default: return localized("纯净截图失败（%@）", error ?? localized("未知错误"))
        }
    }

    private func performCleanScreenshot() {
        guard !screenshotBusy else { return }
        screenshotBusy = true
        screenshotIsError = false
        screenshotStatus = localized("正在保存纯净截图…")
        let targetEngine = engine
        let targetTitle = screenshotGameTitle
        Task { @MainActor in
            let result = await ModifierBridge.captureCleanScreenshotAsync(engine: targetEngine, gameTitle: targetTitle)
            if result.ok {
                let fileName = result.fileName ?? ""
                screenshotStatus = fileName.isEmpty
                    ? localized("纯净截图已保存")
                    : localized("纯净截图已保存：%@", fileName)
                if let path = result.path, !path.isEmpty {
                    lastScreenshotURL = URL(fileURLWithPath: path)
                }
                screenshotIsError = false
            } else {
                screenshotStatus = screenshotErrorMessage(result.error)
                screenshotIsError = true
            }
            screenshotBusy = false
        }
    }
#endif

    private var audioMixerSection: some View {
        Section {
            audioMixerRow(
                title: "主音量",
                value: audioMixer.master,
                range: 0...150,
                muteFlag: AudioMixerState.muteMaster
            ) { state, value in state.master = value }
            audioMixerRow(
                title: "背景音乐 (BGM)",
                value: audioMixer.bgm,
                range: 0...200,
                muteFlag: AudioMixerState.muteBgm
            ) { state, value in state.bgm = value }
            audioMixerRow(
                title: audioMixer.hasVoice ? "音效 (SE)" : "音效与语音",
                value: audioMixer.se,
                range: 0...200,
                muteFlag: AudioMixerState.muteSe
            ) { state, value in state.se = value }
            if audioMixer.hasVoice {
                audioMixerRow(
                    title: "角色语音",
                    value: audioMixer.voice,
                    range: 0...200,
                    muteFlag: AudioMixerState.muteVoice
                ) { state, value in state.voice = value }
            }
            Button("恢复默认") {
                var reset = audioMixer
                reset.master = 100
                reset.bgm = 100
                reset.se = 100
                reset.voice = 100
                reset.muteMask = 0
                applyAudioMixer(reset)
            }
            .disabled(audioMixer.isDefault)
        } header: {
            Text("独立混音器")
        } footer: {
            Text("拖动滑块或切换静音实时生效，不修改游戏自带音量设置。")
        }
    }

    private func audioMixerRow(
        title: String,
        value: Int,
        range: ClosedRange<Int>,
        muteFlag: UInt32,
        updateValue: @escaping (inout AudioMixerState, Int) -> Void
    ) -> some View {
        let muted = audioMixer.isMuted(muteFlag)
        return VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 8) {
                Text(localized(title))
                    .font(.subheadline.weight(.medium))
                Spacer()
                Text(muted ? localized("已静音") : "\(value)%")
                    .font(.caption.weight(.semibold))
                    .foregroundColor(muted ? .red : .secondary)
                    .monospacedDigit()
                Button {
                    var next = audioMixer
                    next.toggleMute(muteFlag)
                    applyAudioMixer(next)
                } label: {
                    Image(systemName: muted ? "speaker.slash.fill" : "speaker.wave.2.fill")
                        .foregroundColor(muted ? .red : .accentColor)
                }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .accessibilityLabel(localized(muted ? "取消静音" : "静音"))
            }
            Slider(
                value: Binding(
                    get: { Double(value) },
                    set: { newValue in
                        let pct = Int(newValue.rounded())
                        var next = audioMixer
                        updateValue(&next, pct)
                        if pct > 0 && next.isMuted(muteFlag) {
                            next.setMuted(muteFlag, false)
                        }
                        applyAudioMixer(next)
                    }
                ),
                in: Double(range.lowerBound)...Double(range.upperBound),
                step: 5
            )
            .opacity(muted ? 0.45 : 1.0)
        }
        .padding(.vertical, 2)
    }

    private func applyAudioMixer(_ next: AudioMixerState) {
        let clamped = next.clamped()
        guard clamped != audioMixer else { return }
        audioMixer = clamped
        ModifierBridge.setAudioMixer(
            isSystem35: engine == .system35,
            master: clamped.master,
            bgm: clamped.bgm,
            se: clamped.se,
            voice: clamped.voice,
            muteMask: clamped.muteMask
        )
        if let gameID = ModifierBridge.displayScaleGame ?? ModifierBridge.activeGameID ?? game?.id, !gameID.isEmpty {
            ModifierBridge.saveAudioMixer(clamped, for: gameID)
        }
    }

    private var streamerSection: some View {
        Section {
            if let enabled = ModifierBridge.streamerToggleState(in: live, mask: mask) {
                Button(localized(enabled ? "主播模式 · 已开启" : "主播模式 · 已关闭")) {
                    ModifierBridge.setStreamerMode(!enabled)
                    mask = ModifierBridge.lockMask(MODIFIER_LOCK_RANCE10)
                    live.removeValue(forKey: "streamerMode")
                    refreshID += 1
                }
            } else {
                Text("不支持主播模式").foregroundColor(.secondary)
            }
        }
    }

    private var rance10Panels: some View {
        Section {
            if live["inGame"] as? Bool != true { Text("请先进入游戏").foregroundColor(.secondary) }
            NavigationLink("战斗指令") { battlePanel }
            editorLink("资源与回合", fields: [
                .init("turn", "回合"), .init("difficulty", "难度"), .init("foodTicket", "食券"),
                .init("honor", "勋章"), .init("friendPoint", "友情点"), .init("totalExp", "累计经验"),
                .init("partyRank", "部队等级"), .init("itemStar", "装备星级"), .init("hannyZippo", "悔棋次数"),
            ])
            editorLink("部队与属性", fields: [
                .init("partyHp", "当前 HP"), .init("partyMaxHp", "最大 HP"), .init("partyAvailCount", "出击人数"),
                .init("partyIsFixStatus", "固定属性（0/1）"), .init("partyAtk", "部队攻击力"),
                .init("atkPerPhys", "物攻加成 %"), .init("atkPerMag", "魔攻加成 %"),
                .init("defPerPhys", "物防加成 %"), .init("defPerMag", "魔防加成 %"),
                .init("perCrit", "暴击率 %"), .init("perMulti", "连击率 %"), .init("perExpUp", "经验加成 %"),
                .init("perFindTreasure", "宝箱掉落率 %"),
            ])
            editorLink("四国与人口", fields: [
                .init("humanCount", "存活人口"), .init("humanDead", "死亡人口"), .init("seaPlayerArmy", "船团兵力"),
                .init("leazasPArmy", "利萨斯我军"), .init("helmanPArmy", "赫尔曼我军"),
                .init("zethPArmy", "赛斯我军"), .init("freeCitiesPArmy", "自由都市我军"),
                .init("leazasEArmy", "利萨斯魔军"), .init("helmanEArmy", "赫尔曼魔军"),
                .init("zethEArmy", "赛斯魔军"), .init("freeCitiesEArmy", "自由都市魔军"),
            ])
            editorLink("卡牌与角色", fields: [
                .init("setCardCount", "全卡牌叠卡数"), .init("cardAtkBonus", "全卡牌攻击加成"),
                .init("cardHpBonus", "全卡牌生命加成"), .init("setCharStar", "全角色星级"),
                .init("setCharExp", "全角色经验"),
            ], quickAction: ModifierCheat(title: "全卡牌与角色强化", action: [
                "setCardCount": 99, "cardAtkBonus": 999, "cardHpBonus": 999, "setCharStar": 5, "setCharExp": 999999,
            ], done: "", highRisk: true), confirmOnApply: true)
        } header: { Text("实时修改") }
    }

    private var battlePanel: some View {
        let inBattle = live["inBattle"] as? Bool == true
        return Form {
            Section {
                editorLink("战斗数值", fields: [
                    .init("battleAp", "AP"), .init("battleCombo", "连击"), .init("battleRound", "战斗回合"),
                ], requiresBattle: true)
                if !inBattle { Text("请先进入战斗").foregroundColor(.secondary) }
                Button("敌方 HP 设为 1") { ModifierBridge.send(["killEnemy": true]) }.disabled(!inBattle)
                Button("敌方攻防清零") { ModifierBridge.send(["weakenEnemy": true]) }.disabled(!inBattle)
                Button("我方生命回满") { ModifierBridge.send(["refillPartyHp": true]) }.disabled(!inBattle)
                Button("AP 99 · 连击 999 · 回合 1") {
                    ModifierBridge.send(["battleAp": 99, "battleCombo": 999, "battleRound": 1])
                }.disabled(!inBattle)
                Button("全员蓄力并重置技能") { ModifierBridge.send(["cureAndBoostLeaders": true]) }.disabled(!inBattle)
                Button("宝箱 100% 掉落") {
                    requestConfirmation(
                        title: localized("确认高危修改"),
                        message: localized("即将执行「%@」。此操作会同时开启宝箱掉落锁定并修改本局持续生效的宝箱掉落与幸运参数，生效后难以还原。确定继续吗？", localized("宝箱 100% 掉落"))
                    ) {
                        setMask(mask | ModifierBridge.rance10TreasureBit)
                        ModifierBridge.send(ModifierBridge.rance10TreasureAction)
                    }
                }
            }
        }
        .modifier(HubListStyle())
        .navigationTitle("战斗指令")
        .navigationBarTitleDisplayMode(.inline)
    }

    private func editorLink(_ title: String, fields: [ModifierField], requiresBattle: Bool = false, summary: [String] = [],
                            quickAction: ModifierCheat? = nil, confirmOnApply: Bool = false) -> some View {
        NavigationLink(localized(title)) {
            ModifierEditor(localized(title), fields: fields, state: live, summary: summary,
                           quickAction: quickAction, confirmOnApply: confirmOnApply, apply: ModifierBridge.send)
        }.disabled(live[requiresBattle ? "inBattle" : "inGame"] as? Bool != true)
    }

    private func gamePanels(_ panel: ModifierGamePanel) -> some View {
        Section {
            if live["inGame"] as? Bool != true { Text("请先进入游戏").foregroundColor(.secondary) }
            if panel.game.id == "sengokurance" {
                NavigationLink("战斗指令") {
                    Form {
                        ForEach(ModifierGamePanel.srBattleActions) { action in
                            Button(action.label(in: localized.language)) { ModifierBridge.send(action.action) }
                                .disabled(action.action["srResetAllActions"] == nil && live["inBattle"] as? Bool != true)
                        }
                    }
                    .modifier(HubListStyle())
                    .navigationTitle("战斗指令")
                    .navigationBarTitleDisplayMode(.inline)
                }.disabled(live["inGame"] as? Bool != true)
                NavigationLink("自选物品") {
                    SengokuItemPickerView(live: $live) { refreshID += 1 }
                }.disabled(live["inGame"] as? Bool != true)
            }
            if !panel.resources.isEmpty || panel.resourceAction != nil {
                editorLink(panel.resourceTitle, fields: panel.resources, summary: resourceSummary(panel.game.id),
                           quickAction: panel.resourceAction)
            }
            if ModifierGamePanel.unifiedItemPickerGames.contains(panel.game.id) {
                let isCard = panel.game.id == "rance10" || (live["modItemKind"] as? String) == "card"
                NavigationLink(localized(isCard ? "自选卡牌（已拥有）" : "自选物品")) {
                    UnifiedModItemPickerView(live: $live, isCardMode: isCard) { refreshID += 1 }
                }.disabled(live["inGame"] as? Bool != true)
            }
            if let characters = panel.characters {
                NavigationLink(localized(characters.title)) {
                    characterPanel(characters)
                }.disabled(live["inGame"] as? Bool != true)
            }
        } header: { Text("实时修改") }
    }

    private func resourceSummary(_ id: String) -> [String] {
        func value(_ key: String) -> String { ModifierBridge.integer(live[key]).map(String.init) ?? "—" }
        switch id {
        case "rance01":
            return [localized("手持芯片 %@ / %@", value("handChips"), value("handChipCap")),
                    localized("仓库芯片 %@ / %@", value("storageChips"), value("storageChipCap"))]
        case "rance02":
            return [localized("世界药 %@ · 回城树 %@ · 伤药 %@", value("worldDrug"), value("returnTree"), value("potion")),
                    localized("光玉 %@ · 绳 %@", value("light"), value("rope"))]
        case "sengokurance":
            return [localized("回合 %@", value("turn"))]
        default:
            return []
        }
    }

    private func characterPanel(_ characters: ModifierCharacters) -> some View {
        let rows = characters.rows(in: live) { localized($0) }
        return Form {
            if rows.isEmpty { Text("暂无角色数据").foregroundColor(.secondary) }
            ForEach(rows) { character in
                NavigationLink {
                    ModifierEditor(character.name, fields: characters.fields, state: character.state,
                                   quickAction: ModifierCheat(title: "一键强化", action: characters.boost, done: "", highRisk: true),
                                   confirmOnApply: character.isAllTargets) {
                        ModifierBridge.send(characters.action(for: character, values: $0))
                    }
                } label: {
                    Text(character.name)
                }
            }
        }
        .modifier(HubListStyle())
        .navigationTitle(localized(characters.title))
        .navigationBarTitleDisplayMode(.inline)
    }

    private func system35Section(_ panel: System35ModifierPanel) -> some View {
        Section {
            NavigationLink("属性与战斗") {
                Form {
                    Section {
                        ForEach(panel.fields, id: \.0) { key, label in
                            if let value = ModifierBridge.integer(live[key]) {
                                HStack { Text(localized(label)); Spacer(); Text(String(value)).monospacedDigit() }
                            }
                        }
                    }
                    Section {
                        ForEach(panel.actions) { item in
                            Button(localized(item.label)) {
                                let run = { xsystem35_modifier_apply_action(item.action) }
                                if item.highRisk {
                                    confirmHighRiskAction(label: localized(item.label), isGlobalSave: item.isGlobalSave, perform: run)
                                } else {
                                    run()
                                }
                            }
                        }
                    }
                }
                .modifier(HubListStyle())
                .navigationTitle("属性与战斗")
                .navigationBarTitleDisplayMode(.inline)
            }
        } header: { Text("实时修改") }
    }

    @ViewBuilder
    private func system3Section(_ panel: System35ModifierPanel) -> some View {
        Section {
            if live["inGame"] as? Bool == false {
                Text("请先进入游戏").foregroundColor(.secondary)
            } else {
                ForEach(panel.fields, id: \.0) { key, label in
                    if let value = ModifierBridge.integer(live[key]) {
                        HStack {
                            Text(localized(label))
                            Spacer()
                            Text(String(value))
                                .foregroundColor(.secondary)
                                .monospacedDigit()
                        }
                    }
                }
            }
        } header: { Text("实时数值") }
        Section {
            ForEach(panel.actions) { item in
                Button(localized(item.label)) {
                    let run = { ModifierBridge.applySystem3Action(item.action) }
                    if item.highRisk {
                        confirmHighRiskAction(label: localized(item.label), isGlobalSave: item.isGlobalSave, perform: run)
                    } else {
                        run()
                    }
                }
            }
        } header: { Text("常用作弊") }
    }

    private var cheatCodeSection: some View {
        Section {
            TextField("如 whosyourdaddy / 打败哈尼王 / 餐券10", text: $code)
                .textInputAutocapitalization(.never).disableAutocorrection(true)
                .onSubmit(applyCode)
            HStack {
                Menu("常用作弊码…") {
                    ForEach(ModifierBridge.cheatCodePresets, id: \.code) { preset in
                        Button("\(hubText(preset.title)) · \(preset.code)") { code = preset.code }
                    }
                }
                Spacer()
                Button("执行", action: applyCode).buttonStyle(.borderedProminent)
            }
            if let status { Text(status).font(.footnote).foregroundColor(.secondary) }
        } header: { Text("作弊码") }
    }

    private func lockSection(_ game: ModifierGame) -> some View {
        Section {
            ForEach(game.locks) { lock in
                Toggle(localized(lock.title), isOn: Binding(
                    get: { mask & lock.bit != 0 },
                    set: { on in setMask(on ? mask | lock.bit : mask & ~lock.bit) }))
            }
            Button("全部关闭", role: .destructive) {
                setMask(mask & ~game.locks.reduce(0) { $0 | $1.bit })
            }
        } header: { Text("实时锁定") }
    }

    private var dohnaBattleSection: some View {
        Section {
            if live["inGame"] as? Bool != true { Text("请先进入游戏").foregroundColor(.secondary) }
            NavigationLink("战斗指令") {
                Form {
                    ForEach(ModifierGamePanel.dohnaBattleActions) { action in
                        Button(action.label(in: localized.language)) {
                            ModifierBridge.send(action.action)
                            status = hubText(action.done)
                        }
                        .disabled(action.action["ddBattleHealAllies"] == nil
                                  && live["inBattle"] as? Bool != true)
                    }
                }
                .modifier(HubListStyle())
                .navigationTitle("战斗指令")
                .navigationBarTitleDisplayMode(.inline)
            }.disabled(live["inGame"] as? Bool != true)
            editorLink("资源修改", fields: ModifierGamePanel.dohnaResources)
            NavigationLink(localized(ModifierGamePanel.dohnaPlayers.title)) {
                characterPanel(ModifierGamePanel.dohnaPlayers)
            }.disabled(live["inGame"] as? Bool != true)
            NavigationLink(localized(ModifierGamePanel.dohnaWorkers.title)) {
                characterPanel(ModifierGamePanel.dohnaWorkers)
            }.disabled(live["inGame"] as? Bool != true)
            NavigationLink("自选物品") {
                UnifiedModItemPickerView(live: $live, isCardMode: false) { refreshID += 1 }
            }.disabled(live["inGame"] as? Bool != true)
        } header: { Text("实时修改") }
    }

    private var eveniclePanels: some View {
        Section {
            if live["inGame"] as? Bool != true { Text("请先进入游戏").foregroundColor(.secondary) }
            editorLink("资源修改", fields: ModifierGamePanel.evenicleResources)
            NavigationLink(localized(ModifierGamePanel.evenicleCharacters.title)) {
                characterPanel(ModifierGamePanel.evenicleCharacters)
            }.disabled(live["inGame"] as? Bool != true)
            NavigationLink("自选物品") {
                UnifiedModItemPickerView(live: $live, isCardMode: false) { refreshID += 1 }
            }.disabled(live["inGame"] as? Bool != true)
        } header: { Text("实时修改") }
    }

    private func cheatSection(_ game: ModifierGame) -> some View {
        let requiresInGame = ModifierGamePanel.all.contains(where: { $0.game.id == game.id })
            || ["dohnadohna", "evenicle", "eveniclerance", "eveniclegaiden"].contains(game.id)
        return Section {
            if requiresInGame && live["inGame"] as? Bool != true {
                Text("请先进入游戏").foregroundColor(.secondary)
            }
            ForEach(game.cheats) { cheat in
                Button(cheat.label(in: localized.language)) {
                    let run = {
                        ModifierBridge.send(cheat.action)
                        status = hubText(cheat.done)
                    }
                    if cheat.highRisk {
                        confirmHighRiskAction(label: cheat.label(in: localized.language), isGlobalSave: cheat.isGlobalSave, perform: run)
                    } else {
                        run()
                    }
                }.disabled(requiresInGame
                           && live["inGame"] as? Bool != true
                           && !cheat.isGlobalSave
                           && cheat.action["r02EncountRate"] == nil)
            }
            if !game.supportsCheatCodes, let status { Text(status).foregroundColor(.secondary) }
        } header: { Text("常用作弊") }
    }

    private func requestConfirmation(title: String, message: String, confirmTitle: String? = nil, perform: @escaping () -> Void) {
        pendingConfirmation = PendingModifierConfirmation(title: title, message: message, confirmTitle: confirmTitle, perform: perform)
    }

    private func confirmHighRiskAction(label: String, isGlobalSave: Bool = false, perform: @escaping () -> Void) {
        let message = isGlobalSave
            ? localized("即将执行「%@」。此操作会写入全局解锁或鉴赏存档，影响范围较大且通常无法直接撤销，建议先备份存档。确定继续吗？", label)
            : localized("即将执行「%@」。此操作会大幅修改当前游戏进度或批量角色/资源数值，生效后难以还原，建议先手动保存或备份存档。确定继续吗？", label)
        requestConfirmation(title: localized("确认高危修改"), message: message, perform: perform)
    }

    private var liveSection: some View {
        Section {
            let rows = live.compactMap { key, value -> (String, String)? in
                guard value is NSNumber || value is String else { return nil }
                return (key, "\(value)")
            }.sorted { $0.0 < $1.0 }
            ForEach(rows, id: \.0) { row in
                HStack { Text(row.0); Spacer(); Text(row.1).foregroundColor(.secondary).monospacedDigit() }
            }
            Button("刷新") { refreshID += 1 }
        } header: { Text("实时数值") }
    }

    private func applyCode() {
        let trimmed = ModifierBridge.normalizeCheatCode(code)
        if ModifierBridge.applyCheatCode(trimmed) {
            dismiss()
        } else {
            status = hubText("请输入作弊码")
        }
    }

    private func setMask(_ value: Int32) {
        switch engine {
        case .system35:
            xsystem35_modifier_set_locks(value)
            if let gameID = game?.id {
                UserDefaults.standard.set(Int(value), forKey: "modifier.s35.locks.\(gameID)")
            }
        case .system3:
            if let game {
                ModifierBridge.setSystem3LockMask(gameID: game.id, value)
                UserDefaults.standard.set(Int(value), forKey: "modifier.s3.locks.\(game.id)")
            }
        case .system4:
            if let lockGame = game?.lockGame {
                ModifierBridge.setLockMask(lockGame, value)
            } else if let game {
                ModifierBridge.setLockMask(gameID: game.id, value)
            }
        }
        mask = value
    }
}

private struct UnifiedModItemPickerView: View {
    @Binding var live: [String: Any]
    let isCardMode: Bool
    let onRefresh: () -> Void
    @HubLocalizedText private var localized
    @State private var searchText = ""
    @State private var categoryFilter = "all"
    @State private var optimisticCounts: [String: Int] = [:]
    @State private var syncTasks: [String: Task<Void, Never>] = [:]

    private func effectiveCount(for item: UnifiedModItem) -> Int {
        optimisticCounts[item.id] ?? item.count
    }

    @MainActor
    private func applyCount(_ count: Int, to item: UnifiedModItem) {
        let clamped = max(0, min(item.maxCount, count))
        optimisticCounts[item.id] = clamped
        ModifierBridge.send(ModifierGamePanel.modItemEditAction(id: item.id, count: clamped, maxCount: item.maxCount))
        let targetId = item.id
        syncTasks[targetId]?.cancel()
        syncTasks[targetId] = Task { @MainActor in
            defer { syncTasks.removeValue(forKey: targetId) }
            try? await Task.sleep(nanoseconds: 250_000_000)
            guard !Task.isCancelled else { return }
            onRefresh()
            try? await Task.sleep(nanoseconds: 450_000_000)
            guard !Task.isCancelled else { return }
            if optimisticCounts[targetId] == clamped {
                optimisticCounts.removeValue(forKey: targetId)
            }
        }
    }

    var body: some View {
        let allItems = ModifierGamePanel.modItems(in: live)
        let categories = Array(Set(allItems.map(\.category))).sorted()
        let q = searchText.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        let ownedTotal = allItems.reduce(0) { $0 + (effectiveCount(for: $1) > 0 ? 1 : 0) }
        let shown = allItems.filter { item in
            let cnt = effectiveCount(for: item)
            let catOk = categoryFilter == "all" || (categoryFilter == "owned" ? cnt > 0 : item.category == categoryFilter)
            guard catOk else { return false }
            if q.isEmpty { return true }
            return item.name.lowercased().contains(q)
                || item.desc.lowercased().contains(q)
                || item.id.lowercased().contains(q)
        }
        Form {
            Section {
                TextField(localized(isCardMode ? "搜索卡牌名称或编号" : "搜索名称、说明或编号"), text: $searchText)
                    .textInputAutocapitalization(.never)
                    .disableAutocorrection(true)
                if categories.count > 1 || !isCardMode {
                    Picker(localized("分类"), selection: $categoryFilter) {
                        Text("全部").tag("all")
                        ForEach(categories, id: \.self) { cat in
                            Text(localized(UnifiedModItem(id: "", itemId: 0, name: "", desc: "", category: cat,
                                                          type: 0, count: 0, maxCount: 1, stackable: false,
                                                          owner: "", atk: nil, hp: nil).categoryLabelKey))
                                .tag(cat)
                        }
                        Text("已持有").tag("owned")
                    }
                    .pickerStyle(.menu)
                }
            }
            Section {
                if allItems.isEmpty {
                    Text(localized(isCardMode ? "暂无卡牌数据" : "暂无物品数据")).foregroundColor(.secondary)
                } else if shown.isEmpty {
                    Text(localized(isCardMode ? "没有匹配的卡牌" : "没有匹配的物品")).foregroundColor(.secondary)
                } else {
                    ForEach(shown.prefix(200)) { item in
                        let cnt = effectiveCount(for: item)
                        VStack(alignment: .leading, spacing: 6) {
                            HStack(spacing: 6) {
                                Text(item.name).font(.subheadline.weight(.semibold)).lineLimit(1)
                                Spacer()
                                Text(cnt <= 0 ? localized("未持有") : (item.stackable ? "×\(cnt)" : localized("已持有")))
                                    .font(.caption.weight(.bold))
                                    .foregroundColor(cnt > 0 ? .accentColor : .secondary)
                                    .monospacedDigit()
                            }
                            let stats = (item.atk != nil && item.hp != nil) ? "ATK \(item.atk!) · HP \(item.hp!)" : ""
                            let subtitle = [localized(item.categoryLabelKey), stats, item.desc]
                                .filter { !$0.isEmpty }.joined(separator: " · ")
                            if !subtitle.isEmpty {
                                Text(subtitle).font(.caption).foregroundColor(.secondary).lineLimit(2)
                            }
                            HStack(spacing: 8) {
                                Spacer()
                                let cap99 = min(99, item.maxCount)
                                if item.stackable {
                                    Button("+1") { applyCount(cnt + 1, to: item) }
                                        .buttonStyle(.borderedProminent).controlSize(.small).disabled(cnt >= item.maxCount)
                                    Button("+10") { applyCount(cnt + 10, to: item) }
                                        .buttonStyle(.bordered).controlSize(.small).disabled(cnt >= item.maxCount)
                                    Button("\(cap99)") { applyCount(cap99, to: item) }
                                        .buttonStyle(.bordered).controlSize(.small).disabled(cnt >= cap99)
                                    Button("清0", role: .destructive) { applyCount(0, to: item) }
                                        .buttonStyle(.bordered).controlSize(.small).disabled(cnt <= 0)
                                } else if cnt > 0 {
                                    Button("移除", role: .destructive) { applyCount(0, to: item) }
                                        .buttonStyle(.bordered).controlSize(.small)
                                } else {
                                    Button("获得") { applyCount(1, to: item) }
                                        .buttonStyle(.borderedProminent).controlSize(.small)
                                }
                            }
                        }
                        .padding(.vertical, 2)
                    }
                }
            } header: {
                Text(localized("已持有 %lld / %lld · 显示 %lld 项", ownedTotal, allItems.count, shown.count))
            }
        }
        .modifier(HubListStyle())
        .navigationTitle(localized(isCardMode ? "自选卡牌（已拥有）" : "自选物品"))
        .navigationBarTitleDisplayMode(.inline)
        .onDisappear {
            syncTasks.values.forEach { $0.cancel() }
            syncTasks.removeAll()
        }
        .toolbar {
            ToolbarItem(placement: .navigationBarTrailing) {
                Button("刷新") {
                    syncTasks.values.forEach { $0.cancel() }
                    syncTasks.removeAll()
                    optimisticCounts.removeAll()
                    onRefresh()
                }
            }
        }
    }
}

private struct SengokuItemPickerView: View {
    @Binding var live: [String: Any]
    let onRefresh: () -> Void
    @HubLocalizedText private var localized
    @State private var searchText = ""
    @State private var category = 0
    @State private var optimisticCounts: [Int: Int] = [:]
    @State private var syncTasks: [Int: Task<Void, Never>] = [:]
    @State private var pendingBatch: ModifierCheat?

    private var rawItems: [SengokuItem] {
        ModifierGamePanel.sengokuItems(in: live)
    }

    private func effectiveCount(for item: SengokuItem) -> Int {
        optimisticCounts[item.itemId] ?? item.count
    }

    private var ownedCount: Int {
        rawItems.filter { effectiveCount(for: $0) > 0 }.count
    }

    private var filteredItems: [SengokuItem] {
        let q = searchText.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        return rawItems.filter { item in
            let cnt = effectiveCount(for: item)
            let catOk: Bool
            switch category {
            case 0: catOk = true
            case -1: catOk = cnt > 0
            default: catOk = item.type == category
            }
            guard catOk else { return false }
            if q.isEmpty { return true }
            return item.name.lowercased().contains(q)
                || item.desc.lowercased().contains(q)
                || "\(item.itemId)" == q
                || "#\(item.itemId)" == q
        }
    }

    @MainActor
    private func applyCount(_ count: Int, to item: SengokuItem) {
        let clamped = max(0, min(item.stackable ? 99 : 1, count))
        optimisticCounts[item.itemId] = clamped
        ModifierBridge.send(ModifierGamePanel.srItemEditAction(itemId: item.itemId, count: clamped, stackable: item.stackable))
        let targetId = item.itemId
        syncTasks[targetId]?.cancel()
        syncTasks[targetId] = Task { @MainActor in
            defer { syncTasks.removeValue(forKey: targetId) }
            try? await Task.sleep(nanoseconds: 250_000_000)
            guard !Task.isCancelled else { return }
            onRefresh()
            try? await Task.sleep(nanoseconds: 450_000_000)
            guard !Task.isCancelled else { return }
            if optimisticCounts[targetId] == clamped {
                optimisticCounts.removeValue(forKey: targetId)
            }
        }
    }

    var body: some View {
        let allItems = rawItems
        let totalOwned = allItems.reduce(0) { $0 + (effectiveCount(for: $1) > 0 ? 1 : 0) }
        let shown = filteredItems
        Form {
            Section {
                TextField(localized("搜索物品名称、说明或编号"), text: $searchText)
                    .textInputAutocapitalization(.never)
                    .disableAutocorrection(true)
                Picker(localized("分类"), selection: $category) {
                    Text("全部").tag(0)
                    Text("消耗品").tag(1)
                    Text("可装备").tag(2)
                    Text("固定装备").tag(3)
                    Text("事件物品").tag(9)
                    Text("已持有").tag(-1)
                }
                .pickerStyle(.menu)
            }

            Section {
                ForEach(ModifierGamePanel.srItemBatchCheats) { batch in
                    Button(batch.label(in: localized.language)) {
                        pendingBatch = batch
                    }
                    .disabled(allItems.isEmpty || (live["inGame"] as? Bool != true))
                }
            } header: { Text("批量获取") }

            Section {
                if allItems.isEmpty {
                    Text("暂无物品数据").foregroundColor(.secondary)
                } else if shown.isEmpty {
                    Text("没有匹配的物品").foregroundColor(.secondary)
                } else {
                    ForEach(shown) { item in
                        let cnt = effectiveCount(for: item)
                        VStack(alignment: .leading, spacing: 6) {
                            HStack(spacing: 6) {
                                Text("#\(item.itemId) \(item.name)")
                                    .font(.subheadline.weight(.semibold))
                                    .lineLimit(1)
                                Spacer()
                                Text(cnt <= 0 ? localized("未持有") : (item.stackable ? "×\(cnt)" : localized("已持有")))
                                    .font(.caption.weight(.bold))
                                    .foregroundColor(cnt > 0 ? .accentColor : .secondary)
                                    .monospacedDigit()
                            }
                            let ownerText = (cnt > 0 && !item.owner.isEmpty) ? localized("装备中：%@", item.owner) : ""
                            let subtitle = [localized(item.typeLabelKey), ownerText, item.desc]
                                .filter { !$0.isEmpty }
                                .joined(separator: " · ")
                            if !subtitle.isEmpty {
                                Text(subtitle)
                                    .font(.caption)
                                    .foregroundColor(.secondary)
                                    .lineLimit(2)
                            }
                            HStack(spacing: 8) {
                                Spacer()
                                if item.stackable {
                                    Button("+1") { applyCount(cnt + 1, to: item) }
                                        .buttonStyle(.borderedProminent)
                                        .controlSize(.small)
                                        .disabled(cnt >= 99)
                                    Button("+10") { applyCount(cnt + 10, to: item) }
                                        .buttonStyle(.bordered)
                                        .controlSize(.small)
                                        .disabled(cnt >= 99)
                                    Button("99") { applyCount(99, to: item) }
                                        .buttonStyle(.bordered)
                                        .controlSize(.small)
                                        .disabled(cnt >= 99)
                                    Button("清0", role: .destructive) { applyCount(0, to: item) }
                                        .buttonStyle(.bordered)
                                        .controlSize(.small)
                                        .disabled(cnt <= 0)
                                } else if cnt > 0 {
                                    Button("移除", role: .destructive) { applyCount(0, to: item) }
                                        .buttonStyle(.bordered)
                                        .controlSize(.small)
                                } else {
                                    Button("获得") { applyCount(1, to: item) }
                                        .buttonStyle(.borderedProminent)
                                        .controlSize(.small)
                                }
                            }
                        }
                        .padding(.vertical, 2)
                    }
                }
            } header: {
                Text(localized("已持有 %lld / %lld · 显示 %lld 项", totalOwned, allItems.count, shown.count))
            }
        }
        .modifier(HubListStyle())
        .navigationTitle("自选物品")
        .navigationBarTitleDisplayMode(.inline)
        .onDisappear {
            syncTasks.values.forEach { $0.cancel() }
            syncTasks.removeAll()
        }
        .toolbar {
            ToolbarItem(placement: .navigationBarTrailing) {
                Button("刷新") {
                    syncTasks.values.forEach { $0.cancel() }
                    syncTasks.removeAll()
                    optimisticCounts.removeAll()
                    onRefresh()
                }
            }
        }
        .alert(
            localized("确认高危修改"),
            isPresented: Binding(get: { pendingBatch != nil }, set: { if !$0 { pendingBatch = nil } }),
            presenting: pendingBatch
        ) { batch in
            Button("确认执行", role: .destructive) {
                ModifierBridge.send(batch.action)
                optimisticCounts.removeAll()
                Task {
                    try? await Task.sleep(nanoseconds: 250_000_000)
                    onRefresh()
                }
            }
            Button("取消", role: .cancel) {}
        } message: { batch in
            Text(localized("即将执行「%@」。此操作会大幅修改当前游戏进度或批量角色/资源数值，生效后难以还原，建议先手动保存或备份存档。确定继续吗？",
                           batch.label(in: localized.language)))
        }
    }
}

private struct ModifierMenuOrderView: View {
    @Binding var order: [String]
    @HubLocalizedText private var localized

    private func title(for id: String) -> String {
        switch id {
        case "speedAndSkip": return localized("速度与快进")
        case "quickSave": return localized("即时存档")
        case "restart": return localized("快速重启游戏")
        case "audioMixer": return localized("独立混音器")
        case "actions": return localized("操作")
        case "display": return localized("显示")
        case "aiTranslate": return localized("AI 实时翻译")
        case "modifier": return localized("实时修改")
        case "live": return localized("实时数值")
        default: return id
        }
    }

    private func move(index: Int, delta: Int) {
        let target = index + delta
        guard index >= 0, index < order.count, target >= 0, target < order.count else { return }
        var next = order
        next.swapAt(index, target)
        order = ModifierMenuOrderStore.save(next)
    }

    var body: some View {
        Form {
            Section {
                ForEach(Array(order.enumerated()), id: \.element) { idx, item in
                    HStack {
                        Text(title(for: item))
                        Spacer()
                        Button {
                            move(index: idx, delta: -1)
                        } label: {
                            Image(systemName: "arrow.up")
                        }
                        .buttonStyle(.bordered)
                        .controlSize(.small)
                        .disabled(idx == 0)
                        Button {
                            move(index: idx, delta: 1)
                        } label: {
                            Image(systemName: "arrow.down")
                        }
                        .buttonStyle(.bordered)
                        .controlSize(.small)
                        .disabled(idx == order.count - 1)
                    }
                }
            } footer: {
                Text("自定义局内修改器菜单各分组的显示顺序。")
            }
            Section {
                Button("恢复默认顺序") {
                    order = ModifierMenuOrderStore.save(ModifierMenuOrderStore.defaultOrder)
                }
                .disabled(order == ModifierMenuOrderStore.defaultOrder)
            }
        }
        .modifier(HubListStyle())
        .navigationTitle("调整菜单顺序")
        .navigationBarTitleDisplayMode(.inline)
    }
}
