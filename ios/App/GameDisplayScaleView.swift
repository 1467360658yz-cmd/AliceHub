import SwiftUI
import UniformTypeIdentifiers

struct GameDisplayScaleRows: View {
    let gameID: String
    var includeScrollbar: Bool = true
    var openPreview: ((GameDisplayScale) -> Void)?
    @State private var editing: GameDisplayScale?
    @State private var saved: [GameDisplayScale: Int] = [:]

    private var visibleScales: [GameDisplayScale] {
        includeScrollbar ? GameDisplayScale.allCases : [.font]
    }

    var body: some View {
        if let openPreview {
            rows(select: openPreview)
        } else {
            rows { editing = $0 }
                .sheet(item: $editing) { scale in
                    NavigationView { editor(for: scale) }
                        .navigationViewStyle(.stack)
                        .modifier(HubAppearanceModifier())
                        .interactiveDismissDisabled()
                }
        }
    }

    private func rows(select: @escaping (GameDisplayScale) -> Void) -> some View {
        ForEach(visibleScales) { scale in
            if openPreview == nil && scale != visibleScales.first {
                Divider()
            }
            Button { select(scale) } label: {
                HStack {
                    Label(LocalizedStringKey(scale.title), systemImage: scale.symbol)
                    Spacer()
                    Text("\(percent(scale))%").monospacedDigit()
                    if openPreview != nil {
                        Image(systemName: "chevron.right").foregroundColor(.secondary)
                    }
                }
                .frame(minHeight: 44)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
        }
        .onAppear {
            saved = Dictionary(uniqueKeysWithValues: GameDisplayScale.allCases.map { ($0, $0.percent(for: gameID)) })
        }
    }

    private func editor(for scale: GameDisplayScale) -> some View {
        GameDisplayScaleEditor(scale: scale, initialPercent: percent(scale)) { value in
            if let value {
                scale.save(value, for: gameID)
                saved[scale] = value
            }
            editing = nil
        }
    }

    private func percent(_ scale: GameDisplayScale) -> Int {
        saved[scale] ?? scale.percent(for: gameID)
    }
}

struct GameDisplayScaleEditor: View {
    let scale: GameDisplayScale
    let live: Bool
    let preview: (Int) -> Void
    let finish: (Int?) -> Void
    @State private var percent: Int

    init(scale: GameDisplayScale, initialPercent: Int, live: Bool = false,
         preview: @escaping (Int) -> Void = { _ in }, finish: @escaping (Int?) -> Void) {
        self.scale = scale
        self.live = live
        self.preview = preview
        self.finish = finish
        _percent = State(initialValue: initialPercent)
    }

    var body: some View {
        if live {
            ScrollView {
                VStack(spacing: 8) {
                    controls
                    HStack {
                        resetButton
                        Spacer()
                        cancelButton
                        confirmButton.buttonStyle(.borderedProminent)
                    }
                }
                .buttonStyle(.bordered)
                .padding(12)
                .background(HubTheme.surface, in: RoundedRectangle(cornerRadius: 16))
                .shadow(radius: 6)
                .padding(8)
            }
            .frame(maxWidth: 340)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        } else {
            detailEditor
        }
    }

    private var detailEditor: some View {
        ScrollView {
            VStack(spacing: 16) {
                controls
                resetButton
            }
            .buttonStyle(.bordered)
            .modifier(HubCard())
            .padding(20)
            .frame(maxWidth: 560)
            .frame(maxWidth: .infinity)
        }
        .background(HubTheme.background.ignoresSafeArea())
        .navigationTitle(LocalizedStringKey(scale.title))
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            ToolbarItem(placement: .cancellationAction) { cancelButton }
            ToolbarItem(placement: .confirmationAction) { confirmButton }
        }
    }

    @ViewBuilder private var controls: some View {
        HStack {
            if live { Text(LocalizedStringKey(scale.title)).font(.headline) }
            Text("\(percent)%").font(.title2.bold()).monospacedDigit()
            Spacer()
            Button("−\(scale.step)%") { select(percent - scale.step) }
                .disabled(percent == scale.range.lowerBound)
            Button("+\(scale.step)%") { select(percent + scale.step) }
                .disabled(percent == scale.range.upperBound)
        }
        Slider(value: Binding(get: { Double(percent) }, set: { percent = Int($0) }),
               in: Double(scale.range.lowerBound)...Double(scale.range.upperBound), step: 1,
               onEditingChanged: { editing in if !editing { preview(percent) } },
               label: { Text(LocalizedStringKey(scale.title)) })
        .accessibilityValue(Text("\(percent)%"))
        LazyVGrid(columns: Array(repeating: GridItem(.flexible()), count: 3)) {
            ForEach(scale.presets, id: \.self) { preset in
                Button("\(preset)%") { select(preset) }
                    .frame(maxWidth: .infinity)
            }
        }
    }

    private var resetButton: some View { Button("恢复默认") { finish(GameDisplayScale.defaultPercent) } }
    private var cancelButton: some View { Button("取消") { finish(nil) } }
    private var confirmButton: some View { Button("确定") { finish(percent) } }

    private func select(_ value: Int) {
        percent = scale.clamped(value)
        preview(percent)
    }
}

private extension GameDisplayScale {
    var title: String { self == .font ? "字体大小" : "滚动条" }
    var symbol: String { self == .font ? "textformat.size" : "scroll" }
}

struct GameUpscalingSettingsView: View {
    let game: Game
    @ObservedObject var library: GameLibrary
    @Environment(\.dismiss) private var dismiss
    @HubLocalizedText private var localized
    @State private var defaultsRevision = 0

    private var config: GameLibrary.GameUpscalingConfig {
        _ = defaultsRevision
        return library.upscalingConfig(for: game)
    }

    private func update(_ next: GameLibrary.GameUpscalingConfig) {
        let normalized = next.normalized()
        library.setUpscalingConfig(normalized, for: game)
        if game.engine == .system4 {
#if os(macOS)
            ModifierBridge.reloadUpscaler(for: game.id, engine: .system4)
#else
            if ModifierBridge.activeEngine == .system4 && ModifierBridge.activeGameID == game.id {
                ModifierBridge.reloadUpscaler(for: game.id, engine: .system4)
            }
#endif
        } else if game.engine == .system3 {
            if ModifierBridge.activeEngine == .system35 && ModifierBridge.activeGameID == game.id {
                ModifierBridge.reloadUpscaler(for: game.id, engine: .system35)
            }
        }
    }

    private var applyNoticeKey: String {
        switch game.engine {
        case .system4: return "System 4 游戏运行中修改超分配置将实时生效，无需重启。"
        case .system3, .legacySystem3: return "修改后的超分配置将在下次启动游戏时生效。"
        }
    }

    private var engineSummaryKey: String {
        switch game.engine {
        case .system4: return "System 4 · OpenGL ES / Metal 实时着色器管线"
        case .system3: return "System 3.5–3.9 · SDL2 2× 高清重采样滤镜"
        case .legacySystem3: return "System 1–3 · SDL2 2× 高清重采样滤镜"
        }
    }

    var body: some View {
        let cfg = config
        let matchedPreset = cfg.matchingPreset
        NavigationView {
            ScrollView {
                VStack(alignment: .leading, spacing: 20) {
                    VStack(alignment: .leading, spacing: 8) {
                        HStack(alignment: .center, spacing: 10) {
                            VStack(alignment: .leading, spacing: 4) {
                                Text(verbatim: game.name)
                                    .font(.headline)
                                    .foregroundColor(HubTheme.text)
                                    .lineLimit(1)
                                Text(LocalizedStringKey(engineSummaryKey))
                                    .font(.caption)
                                    .foregroundColor(HubTheme.secondary)
                            }
                            Spacer(minLength: 8)
                            Text(verbatim: cfg.shortSummary { localized($0) })
                                .font(.caption.weight(.semibold))
                                .lineLimit(1)
                                .padding(.horizontal, 10).padding(.vertical, 5)
                                .foregroundColor(cfg.mode == .standard ? HubTheme.secondary : HubTheme.primaryChip)
                                .background(cfg.mode == .standard ? HubTheme.variant : HubTheme.primaryChipBackground)
                                .clipShape(Capsule())
                        }
                        Text(LocalizedStringKey(applyNoticeKey))
                            .font(.caption)
                            .foregroundColor(HubTheme.secondary)
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .modifier(HubCard())

                    VStack(alignment: .leading, spacing: 10) {
                        Text("场景预设").font(.headline).foregroundColor(HubTheme.text)
                        LazyVGrid(columns: [GridItem(.adaptive(minimum: 104), spacing: 8)], spacing: 8) {
                            ForEach(GameLibrary.GameUpscalingPreset.allCases) { preset in
                                let selected = preset == matchedPreset
                                Button {
                                    update(preset.config)
                                } label: {
                                    Text(LocalizedStringKey(preset.labelKey))
                                        .font(.subheadline.weight(.semibold))
                                        .lineLimit(1)
                                        .frame(maxWidth: .infinity)
                                        .padding(.horizontal, 10)
                                        .padding(.vertical, 9)
                                        .foregroundColor(selected ? HubTheme.onPrimary : HubTheme.text)
                                        .background(selected ? HubTheme.primary : HubTheme.surface)
                                        .overlay(
                                            RoundedRectangle(cornerRadius: 12, style: .continuous)
                                                .stroke(selected ? Color.clear : HubTheme.variant, lineWidth: 1)
                                        )
                                        .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
                                }
                                .buttonStyle(.plain)
                            }
                        }
                    }

                    VStack(alignment: .leading, spacing: 10) {
                        Text("超分算法").font(.headline).foregroundColor(HubTheme.text)
                        VStack(spacing: 0) {
                            ForEach(Array(GameLibrary.GameUpscaler.allCases.enumerated()), id: \.element.id) { index, mode in
                                let selected = cfg.mode == mode
                                Button {
                                    if cfg.mode != mode {
                                        update(.defaults(for: mode))
                                    }
                                } label: {
                                    HStack(alignment: .top, spacing: 12) {
                                        Image(systemName: selected ? "checkmark.circle.fill" : "circle")
                                            .font(.system(size: 20))
                                            .foregroundColor(selected ? HubTheme.primary : HubTheme.secondary)
                                            .padding(.top, 1)
                                        VStack(alignment: .leading, spacing: 4) {
                                            HStack(spacing: 8) {
                                                Text(LocalizedStringKey(mode.labelKey))
                                                    .font(.body.weight(.semibold))
                                                    .foregroundColor(selected ? HubTheme.primary : HubTheme.text)
                                                HubBadge(title: mode.badgeKey, tone: selected ? .primary : .neutral)
                                            }
                                            Text(LocalizedStringKey(mode.descriptionKey))
                                                .font(.caption)
                                                .foregroundColor(HubTheme.secondary)
                                                .multilineTextAlignment(.leading)
                                        }
                                        Spacer(minLength: 0)
                                    }
                                    .padding(.vertical, 10)
                                    .contentShape(Rectangle())
                                }
                                .buttonStyle(.plain)
                                if index < GameLibrary.GameUpscaler.allCases.count - 1 {
                                    Divider()
                                }
                            }
                        }
                        .modifier(HubCard())
                    }

                    if cfg.mode != .standard {
                        VStack(alignment: .leading, spacing: 10) {
                            Text("算法参数微调").font(.headline).foregroundColor(HubTheme.text)
                            VStack(alignment: .leading, spacing: 16) {
                                if cfg.mode.supportsStrength {
                                    VStack(alignment: .leading, spacing: 6) {
                                        HStack {
                                            Text(LocalizedStringKey(
                                                cfg.mode == .lanczos || cfg.mode == .catmullRom
                                                    ? "后置微锐化"
                                                    : (cfg.mode == .xbrz ? "边缘平滑强度" : "锐化增强强度")
                                            ))
                                                .font(.subheadline.weight(.semibold))
                                            Spacer()
                                            Text("\(cfg.strength)%")
                                                .font(.subheadline.weight(.semibold))
                                                .monospacedDigit()
                                                .foregroundColor(HubTheme.primary)
                                        }
                                        Slider(
                                            value: Binding(
                                                get: { Double(cfg.strength) },
                                                set: {
                                                    var next = cfg
                                                    next.strength = Int($0.rounded())
                                                    update(next)
                                                }
                                            ),
                                            in: 0...200,
                                            step: 5
                                        )
                                        Text("控制边缘清晰度、锐化或矢量融合幅度（0%–200%）。")
                                            .font(.caption)
                                            .foregroundColor(HubTheme.secondary)
                                    }
                                    Divider()
                                }

                                if cfg.mode.supportsDeblur {
                                    VStack(alignment: .leading, spacing: 6) {
                                        HStack {
                                            Text("边缘去模糊 / 线条收细")
                                                .font(.subheadline.weight(.semibold))
                                            Spacer()
                                            Text("\(cfg.deblur)%")
                                                .font(.subheadline.weight(.semibold))
                                                .monospacedDigit()
                                                .foregroundColor(HubTheme.primary)
                                        }
                                        Slider(
                                            value: Binding(
                                                get: { Double(cfg.deblur) },
                                                set: {
                                                    var next = cfg
                                                    next.deblur = Int($0.rounded())
                                                    update(next)
                                                }
                                            ),
                                            in: 0...100,
                                            step: 5
                                        )
                                        Text("收紧 Anime4K 暗部描边与发丝模糊，同时保持色块柔和。")
                                            .font(.caption)
                                            .foregroundColor(HubTheme.secondary)
                                    }
                                    Divider()
                                }

                                if cfg.mode.supportsEdgeThreshold {
                                    VStack(alignment: .leading, spacing: 6) {
                                        HStack {
                                            Text("边缘检测阈值 / 噪点抑制")
                                                .font(.subheadline.weight(.semibold))
                                            Spacer()
                                            Text("\(cfg.edgeThreshold)%")
                                                .font(.subheadline.weight(.semibold))
                                                .monospacedDigit()
                                                .foregroundColor(HubTheme.primary)
                                        }
                                        Slider(
                                            value: Binding(
                                                get: { Double(cfg.edgeThreshold) },
                                                set: {
                                                    var next = cfg
                                                    next.edgeThreshold = Int($0.rounded())
                                                    update(next)
                                                }
                                            ),
                                            in: 0...100,
                                            step: 5
                                        )
                                        Text("忽略低于阈值的平滑渐变与杂色噪点，避免肤色起噪（0%–100%）。")
                                            .font(.caption)
                                            .foregroundColor(HubTheme.secondary)
                                    }
                                    Divider()
                                }

                                if cfg.mode.supportsSoftness {
                                    VStack(alignment: .leading, spacing: 6) {
                                        HStack {
                                            Text(LocalizedStringKey(cfg.mode == .sharpBilinear ? "像素边缘过渡柔度" : "画面柔和度 / 柔化混合"))
                                                .font(.subheadline.weight(.semibold))
                                            Spacer()
                                            Text("\(cfg.softness)%")
                                                .font(.subheadline.weight(.semibold))
                                                .monospacedDigit()
                                                .foregroundColor(HubTheme.primary)
                                        }
                                        Slider(
                                            value: Binding(
                                                get: { Double(cfg.softness) },
                                                set: {
                                                    var next = cfg
                                                    next.softness = Int($0.rounded())
                                                    update(next)
                                                }
                                            ),
                                            in: 0...100,
                                            step: 5
                                        )
                                        Text("适度混入平滑插值或放宽像素边界，减轻生硬感与抖动（0%–100%）。")
                                            .font(.caption)
                                            .foregroundColor(HubTheme.secondary)
                                    }
                                    Divider()
                                }

                                if cfg.mode.supportsAntiRinging {
                                    Toggle(isOn: Binding(
                                        get: { cfg.antiRinging },
                                        set: {
                                            var next = cfg
                                            next.antiRinging = $0
                                            update(next)
                                        }
                                    )) {
                                        VStack(alignment: .leading, spacing: 3) {
                                            Text("抗振铃保护")
                                                .font(.subheadline.weight(.semibold))
                                            Text("限制局部亮度过冲，避免人物发丝与文字边缘出现白边光晕。")
                                                .font(.caption)
                                                .foregroundColor(HubTheme.secondary)
                                        }
                                    }
                                    Divider()
                                }

                                VStack(alignment: .leading, spacing: 6) {
                                    HStack {
                                        Text("最低生效倍率")
                                            .font(.subheadline.weight(.semibold))
                                        Spacer()
                                        Text(String(format: "%.2f×", Double(cfg.minScalePercent) / 100.0))
                                            .font(.subheadline.weight(.semibold))
                                            .monospacedDigit()
                                            .foregroundColor(HubTheme.primary)
                                    }
                                    Slider(
                                        value: Binding(
                                            get: { Double(cfg.minScalePercent) },
                                            set: {
                                                var next = cfg
                                                next.minScalePercent = Int($0.rounded())
                                                update(next)
                                            }
                                        ),
                                        in: 100...200,
                                        step: 5
                                    )
                                    Text("仅当实际显示尺寸超过原分辨率此倍率时才启用超分滤镜。")
                                        .font(.caption)
                                        .foregroundColor(HubTheme.secondary)
                                }
                            }
                            .modifier(HubCard())
                        }

                        VStack(alignment: .leading, spacing: 10) {
                            Text("色彩与明暗微调").font(.headline).foregroundColor(HubTheme.text)
                            VStack(alignment: .leading, spacing: 16) {
                                VStack(alignment: .leading, spacing: 6) {
                                    HStack {
                                        Text("色彩鲜艳度（自然饱和度）")
                                            .font(.subheadline.weight(.semibold))
                                        Spacer()
                                        Text(cfg.vibrance > 0 ? "+\(cfg.vibrance)%" : "\(cfg.vibrance)%")
                                            .font(.subheadline.weight(.semibold))
                                            .monospacedDigit()
                                            .foregroundColor(HubTheme.primary)
                                    }
                                    Slider(
                                        value: Binding(
                                            get: { Double(cfg.vibrance) },
                                            set: {
                                                var next = cfg
                                                next.vibrance = Int($0.rounded())
                                                update(next)
                                            }
                                        ),
                                        in: -50...50,
                                        step: 5
                                    )
                                    Text("优先增强或柔和低饱和色彩，保护肤色不溢出（-50% 至 +50%）。")
                                        .font(.caption)
                                        .foregroundColor(HubTheme.secondary)
                                }
                                Divider()
                                VStack(alignment: .leading, spacing: 6) {
                                    HStack {
                                        Text("画面伽马 / 明暗对比")
                                            .font(.subheadline.weight(.semibold))
                                        Spacer()
                                        Text(String(format: "%.2f", Double(cfg.gammaPercent) / 100.0))
                                            .font(.subheadline.weight(.semibold))
                                            .monospacedDigit()
                                            .foregroundColor(HubTheme.primary)
                                    }
                                    Slider(
                                        value: Binding(
                                            get: { Double(cfg.gammaPercent) },
                                            set: {
                                                var next = cfg
                                                next.gammaPercent = Int($0.rounded())
                                                update(next)
                                            }
                                        ),
                                        in: 70...130,
                                        step: 5
                                    )
                                    Text("微调暗部提亮与整体层次感（0.70–1.30，1.00 为原画）。")
                                        .font(.caption)
                                        .foregroundColor(HubTheme.secondary)
                                }
                            }
                            .modifier(HubCard())
                        }
                    }

                    HStack(spacing: 10) {
                        Button {
                            update(.defaults(for: cfg.mode))
                        } label: {
                            Label("重置算法参数", systemImage: "arrow.counterclockwise")
                                .font(.subheadline.weight(.semibold))
                                .frame(maxWidth: .infinity, minHeight: 42)
                                .foregroundColor(HubTheme.primary)
                                .background(HubTheme.variant)
                                .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
                        }
                        .buttonStyle(.plain)
                        .disabled(cfg.mode == .standard || cfg.isModeDefaults)
                        .opacity((cfg.mode == .standard || cfg.isModeDefaults) ? 0.45 : 1)

                        Button {
                            update(.standard)
                        } label: {
                            Text("恢复默认原画")
                                .font(.subheadline.weight(.semibold))
                                .frame(maxWidth: .infinity, minHeight: 42)
                                .foregroundColor(HubTheme.primary)
                                .background(HubTheme.variant)
                                .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
                        }
                        .buttonStyle(.plain)
                        .disabled(cfg.mode == .standard)
                        .opacity(cfg.mode == .standard ? 0.45 : 1)
                    }
                }
                .padding(20)
                .frame(maxWidth: 640)
                .frame(maxWidth: .infinity)
            }
            .background(HubTheme.background.ignoresSafeArea())
            .navigationTitle("画面超分")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("完成") { dismiss() }
                }
            }
        }
        .navigationViewStyle(.stack)
        .onReceive(NotificationCenter.default.publisher(for: GameUpscaling.didChangeNotification)) { note in
            if let changedGameID = note.userInfo?["gameID"] as? String, changedGameID != game.id {
                return
            }
            defaultsRevision &+= 1
        }
#if os(macOS)
        .frame(minWidth: 540, minHeight: 580)
#endif
    }
}

struct CustomFontSettingsView: View {
    let game: Game?
    let documents: URL
    var presentedAsSheet: Bool = true
    @Environment(\.dismiss) private var dismiss
    @HubLocalizedText private var localized
    @State private var fonts: [CustomFontItem] = []
    @State private var selectedName: String? = nil
    @State private var importing = false
    @State private var deletingFont: CustomFontItem? = nil
    @State private var errorMessage: String? = nil

    private var store: CustomFontStore {
        CustomFontStore(documents: documents)
    }

    private static var allowedTypes: [UTType] {
        var types: [UTType] = [.font]
        for ext in ["ttf", "otf", "ttc", "otc"] {
            if let type = UTType(filenameExtension: ext), !types.contains(type) {
                types.append(type)
            }
        }
        return types
    }

    var body: some View {
        Group {
            if presentedAsSheet {
                NavigationView {
                    content
                        .toolbar {
                            ToolbarItem(placement: .confirmationAction) {
                                Button("完成") { dismiss() }
                            }
                        }
                }
                .navigationViewStyle(.stack)
#if os(macOS)
                .frame(minWidth: 540, minHeight: 520)
#endif
            } else {
                content
            }
        }
    }

    private var content: some View {
        List {
            if let game {
                Section {
                    Button {
                        selectFont(nil, for: game)
                    } label: {
                        HStack {
                            VStack(alignment: .leading, spacing: 2) {
                                Text("跟随系统默认字体").foregroundColor(HubTheme.text)
                                Text("默认字体").font(.caption).foregroundColor(HubTheme.secondary)
                            }
                            Spacer()
                            if selectedName == nil {
                                Image(systemName: "checkmark").foregroundColor(HubTheme.primary)
                            }
                        }
                        .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                    NavigationLink {
                        FontAdjustmentEditorView(
                            gameID: game.id,
                            fontID: store.activeFontID(for: game.id),
                            fontDisplayName: selectedName
                        )
                    } label: {
                        HubActionLabel(title: "排版微调", symbol: "textformat.size.larger", navigates: false)
                    }
                } header: {
                    Text(verbatim: game.name)
                }.listRowBackground(HubTheme.surface)
            }

            Section {
                Button {
                    importing = true
                } label: {
                    HubActionLabel(title: "导入字体文件", symbol: "plus.circle", navigates: false)
                }
                .buttonStyle(.plain)

                if fonts.isEmpty {
                    Text("暂无自定义字体")
                        .foregroundColor(HubTheme.secondary)
                } else {
                    ForEach(fonts) { item in
                        HStack(spacing: 12) {
                            if let game {
                                Button {
                                    selectFont(item.name, for: game)
                                } label: {
                                    HStack {
                                        Text(verbatim: item.name)
                                            .foregroundColor(HubTheme.text)
                                            .lineLimit(1)
                                        Spacer()
                                        if selectedName == item.name {
                                            Image(systemName: "checkmark")
                                                .foregroundColor(HubTheme.primary)
                                        }
                                    }
                                    .contentShape(Rectangle())
                                }
                                .buttonStyle(.plain)
                            } else {
                                Text(verbatim: item.name)
                                    .foregroundColor(HubTheme.text)
                                    .lineLimit(1)
                                Spacer()
                            }
                            Button(role: .destructive) {
                                deletingFont = item
                            } label: {
                                Image(systemName: "trash")
                                    .foregroundColor(.red)
                            }
                            .buttonStyle(.plain)
                            .accessibilityLabel(localized("删除字体"))
                        }
                    }
                }
            } header: {
                Text("自定义字体")
            } footer: {
                Text("支持 TTF / OTF / TTC / OTC 字体文件，重启游戏后生效。")
            }.listRowBackground(HubTheme.surface)
        }
        .listStyle(.insetGrouped).modifier(HubListStyle())
        .navigationTitle(localized(game == nil ? "字体管理" : "字体设置"))
        .navigationBarTitleDisplayMode(.inline)
        .onAppear(perform: reload)
        .fileImporter(isPresented: $importing, allowedContentTypes: Self.allowedTypes, allowsMultipleSelection: false) { result in
            switch result {
            case .success(let urls):
                guard let url = urls.first else { return }
                importPickedFont(from: url)
            case .failure(let error):
                errorMessage = error.localizedDescription
            }
        }
        .alert(
            localized("删除字体？"),
            isPresented: Binding(get: { deletingFont != nil }, set: { if !$0 { deletingFont = nil } }),
            presenting: deletingFont
        ) { item in
            Button("取消", role: .cancel) {}
            Button("删除", role: .destructive) {
                do {
                    try store.deleteFont(named: item.name)
                    reload()
                } catch {
                    errorMessage = error.localizedDescription
                }
            }
        } message: { item in
            Text(localized("确认删除字体「%@」？", item.name))
        }
        .alert(
            localized("字体设置"),
            isPresented: Binding(get: { errorMessage != nil }, set: { if !$0 { errorMessage = nil } })
        ) {
            Button("好", role: .cancel) { errorMessage = nil }
        } message: {
            Text(errorMessage ?? "")
        }
    }

    private func reload() {
        fonts = store.listFonts()
        if let game {
            selectedName = store.resolveFontURL(for: game.id)?.lastPathComponent
        }
    }

    private func selectFont(_ name: String?, for game: Game) {
        store.setSelectedFont(name, for: game.id)
        selectedName = name
    }

    private func importPickedFont(from url: URL) {
        let access = url.startAccessingSecurityScopedResource()
        defer { if access { url.stopAccessingSecurityScopedResource() } }
        do {
            let item = try store.importFont(from: url)
            if let game {
                store.setSelectedFont(item.name, for: game.id)
            }
            reload()
        } catch let fontError as CustomFontStore.FontError {
            errorMessage = localized(fontError.localizationKey)
        } catch {
            errorMessage = error.localizedDescription
        }
    }
}

struct FontAdjustmentEditorView: View {
    let gameID: String
    let fontID: String
    var fontDisplayName: String? = nil
    @HubLocalizedText private var localized
    @State private var config: FontAdjustmentConfig

    init(gameID: String, fontID: String, fontDisplayName: String? = nil) {
        self.gameID = gameID
        self.fontID = fontID
        self.fontDisplayName = fontDisplayName
        _config = State(initialValue: FontAdjustmentStore.load(for: gameID, fontID: fontID))
    }

    private func commit(_ next: FontAdjustmentConfig) {
        let norm = next.normalized()
        config = norm
        FontAdjustmentStore.save(norm, for: gameID, fontID: fontID)
        ModifierBridge.applyFontAdjustments(for: gameID, fontID: fontID, config: norm)
    }

    var body: some View {
        List {
            Section {
                VStack(alignment: .leading, spacing: 6) {
                    HStack {
                        Text("字体大小")
                        Spacer()
                        Text("\(config.fontSizePercent)%").foregroundColor(.secondary).monospacedDigit()
                    }
                    Slider(
                        value: Binding(
                            get: { Double(config.fontSizePercent) },
                            set: { var n = config; n.fontSizePercent = Int($0.rounded()); commit(n) }
                        ),
                        in: Double(FontAdjustmentConfig.minFontSizePercent)...Double(FontAdjustmentConfig.maxFontSizePercent),
                        step: 5
                    )
                }
                VStack(alignment: .leading, spacing: 6) {
                    HStack {
                        Text("字间距")
                        Spacer()
                        Text("\(config.letterSpacingPercent)%").foregroundColor(.secondary).monospacedDigit()
                    }
                    Slider(
                        value: Binding(
                            get: { Double(config.letterSpacingPercent) },
                            set: { var n = config; n.letterSpacingPercent = Int($0.rounded()); commit(n) }
                        ),
                        in: Double(FontAdjustmentConfig.minSpacingPercent)...Double(FontAdjustmentConfig.maxSpacingPercent),
                        step: 5
                    )
                }
                VStack(alignment: .leading, spacing: 6) {
                    HStack {
                        Text("行间距")
                        Spacer()
                        Text("\(config.lineSpacingPercent)%").foregroundColor(.secondary).monospacedDigit()
                    }
                    Slider(
                        value: Binding(
                            get: { Double(config.lineSpacingPercent) },
                            set: { var n = config; n.lineSpacingPercent = Int($0.rounded()); commit(n) }
                        ),
                        in: Double(FontAdjustmentConfig.minSpacingPercent)...Double(FontAdjustmentConfig.maxSpacingPercent),
                        step: 5
                    )
                }
                Toggle("防溢出保护", isOn: Binding(
                    get: { config.overflowGuard },
                    set: { var n = config; n.overflowGuard = $0; commit(n) }
                ))
                Button("恢复默认") {
                    commit(.standard)
                }
                .disabled(config.isDefault)
            } header: {
                Text(verbatim: fontDisplayName ?? localized("默认字体"))
            } footer: {
                Text("排版参数按游戏与当前字体内容哈希独立保存，切换字体时自动切换对应微调配置。")
            }.listRowBackground(HubTheme.surface)
        }
        .listStyle(.insetGrouped)
        .modifier(HubListStyle())
        .navigationTitle(localized("排版微调"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
