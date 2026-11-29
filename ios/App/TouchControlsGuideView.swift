import SwiftUI

enum TouchGuideEngine: String, CaseIterable, Identifiable {
    case system35 = "System 3.5"
    case system4 = "System 4"
    case legacySystem3 = "System 1–3"

    var id: String { rawValue }

    static func from(_ engine: GameEngine) -> TouchGuideEngine {
        switch engine {
        case .system3: return .system35
        case .system4: return .system4
        case .legacySystem3: return .legacySystem3
        }
    }
}

struct TouchControlItem: Identifiable, Equatable {
    let id: String
    let symbol: String
    let gesture: String
    let replaces: String
    let detail: String
    let emphasized: Bool

    init(id: String, symbol: String, gesture: String, replaces: String, detail: String, emphasized: Bool = false) {
        self.id = id
        self.symbol = symbol
        self.gesture = gesture
        self.replaces = replaces
        self.detail = detail
        self.emphasized = emphasized
    }
}

enum TouchControlsGuide {
    static func subtitleKey(for engine: TouchGuideEngine) -> String {
        switch engine {
        case .system35:
            return "适用于《鬼畜王兰斯》《兰斯 IV》《斗神都市 II》《超昂天使》等 System 3.5 / 3.9 作品"
        case .system4:
            return "适用于《兰斯 01/02/03/06/战国兰斯/08/09/10》《多娜多娜》《夏娃年代记》等 System 4 作品"
        case .legacySystem3:
            return "适用于《兰斯 1/2/3（原版）》《斗神都市》《人鱼 -萝子-》《D.P.S.》等早期 System 1–3 作品"
        }
    }

    static func tipTitleKey(for engine: TouchGuideEngine) -> String {
        switch engine {
        case .system35: return "右键高频操作技巧"
        case .system4: return "常用操作提示"
        case .legacySystem3: return "早期作品触屏说明"
        }
    }

    static func tipBodyKey(for engine: TouchGuideEngine) -> String {
        switch engine {
        case .system35:
            return "《鬼畜王兰斯》等需要频繁右击的作品，除了双指轻点外，还可以单手直接点按画面两侧的黑边触发右键，或在顶部手柄菜单开启「虚拟手柄」使用独立右键按钮。"
        case .system4:
            return "在 iOS 版 System 4 中，双指轻点与点按画面外黑边均可触发右键，双指上下滑可模拟滚轮；如需长按屏幕快进，可在「设置 → 操作」中开启。"
        case .legacySystem3:
            return "System 1–3 原生支持纯触屏操控：单指确认、双指或点击黑边取消，右上角关闭按钮可随时退出游戏。"
        }
    }

    static func items(for engine: TouchGuideEngine) -> [TouchControlItem] {
        switch engine {
        case .system35:
            return [
                TouchControlItem(
                    id: "s35_left",
                    symbol: "hand.tap",
                    gesture: "单指点击 / 拖动",
                    replaces: "鼠标左键 / 移动光标",
                    detail: "点击画面内选项、地图或按钮；按住拖动可连续移动光标或拉动滚动条。"
                ),
                TouchControlItem(
                    id: "s35_right_two_finger",
                    symbol: "hand.draw",
                    gesture: "双指点击（支持双手）",
                    replaces: "鼠标右键 / 取消 / 返回",
                    detail: "双指轻点画面触发右键。支持双手先后轻点，也可一手按住另一手连续点按来快速连点右键。",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s35_right_edge",
                    symbol: "rectangle.inset.filled",
                    gesture: "点击画面外黑边",
                    replaces: "鼠标右键 / 取消 / 返回",
                    detail: "直接点按游戏画面四周的黑边即可单手触发右键，且不会移动当前鼠标位置。",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s35_menu_three_finger",
                    symbol: "line.3.horizontal.circle",
                    gesture: "三指点击",
                    replaces: "鼠标中键 / 系统菜单",
                    detail: "打开 System 3.5 内置菜单，可开关文本快进、调节音量、重置或退出游戏。"
                ),
                TouchControlItem(
                    id: "s35_virtual_pad",
                    symbol: "gamecontroller",
                    gesture: "顶部手柄按钮 / 悬浮魔法棒",
                    replaces: "Ctrl 快进 / 独立右键 / 自定义键位",
                    detail: "点击画面顶部手柄按钮可开启「虚拟手柄」放置独立右键和快捷键，也可直接退出游戏；点击魔法棒可打开修改器与说明。"
                ),
            ]
        case .system4:
            return [
                TouchControlItem(
                    id: "s4_left",
                    symbol: "hand.tap",
                    gesture: "单指点击 / 拖动",
                    replaces: "鼠标左键 / 移动光标",
                    detail: "点击按钮、卡牌或选项；拖动可操作滚动条与拖拽界面；播放过场影片时按住屏幕约 1 秒可跳过。"
                ),
                TouchControlItem(
                    id: "s4_right_two_finger",
                    symbol: "hand.draw",
                    gesture: "双指点击",
                    replaces: "鼠标右键 / 取消 / 隐藏对话",
                    detail: "双指同时轻点屏幕（避免大幅滑动）即可触发右键，用于返回上一级、打开右键菜单或隐藏文本框。",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s4_right_edge",
                    symbol: "rectangle.inset.filled",
                    gesture: "点击画面外黑边",
                    replaces: "鼠标右键 / 取消",
                    detail: "直接点按画面两侧的黑边即可单手触发右键，适合频繁返回或取消。",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s4_wheel",
                    symbol: "arrow.up.arrow.down",
                    gesture: "双指上下滑动",
                    replaces: "鼠标滚轮上 / 下",
                    detail: "打开并浏览历史对话记录（Backlog），或滚动较长的列表界面。"
                ),
                TouchControlItem(
                    id: "s4_long_press",
                    symbol: "forward.fill",
                    gesture: "单指长按（约 1 秒）",
                    replaces: "按住 Ctrl 快进",
                    detail: "在「设置 → 操作」中开启「长按快进（按住 Ctrl）」后，按住画面约 1 秒即可快进对话。"
                ),
                TouchControlItem(
                    id: "s4_virtual_pad",
                    symbol: "gamecontroller",
                    gesture: "顶部手柄按钮 / 悬浮魔法棒",
                    replaces: "虚拟手柄 / 独立右键 / 退出游戏",
                    detail: "点击顶部手柄按钮可开启虚拟手柄、编辑键位或退出游戏；点击悬浮魔法棒可打开修改器、显示缩放与操作说明。"
                ),
            ]
        case .legacySystem3:
            return [
                TouchControlItem(
                    id: "s3_left",
                    symbol: "hand.tap",
                    gesture: "单指点击",
                    replaces: "鼠标左键 / Enter 确认",
                    detail: "推进对话、确认指令或选择画面中的项目。"
                ),
                TouchControlItem(
                    id: "s3_right_two_finger",
                    symbol: "hand.draw",
                    gesture: "双指点击",
                    replaces: "鼠标右键 / Space 取消",
                    detail: "取消当前操作或返回上一级菜单。",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s3_right_edge",
                    symbol: "rectangle.inset.filled",
                    gesture: "点击画面外黑边",
                    replaces: "鼠标右键 / Space 取消",
                    detail: "在宽屏设备上直接点击左右黑边即可单手触发取消 / 右键。",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s3_quit",
                    symbol: "xmark.circle",
                    gesture: "右上角关闭按钮",
                    replaces: "退出游戏",
                    detail: "点击屏幕右上角关闭按钮可安全退出当前游戏。"
                ),
            ]
        }
    }
}

struct TouchControlsGuideView: View {
    @State private var selectedEngine: TouchGuideEngine
    let onDone: (() -> Void)?
    @HubLocalizedText private var localized

    init(initialEngine: TouchGuideEngine = .system35, onDone: (() -> Void)? = nil) {
        _selectedEngine = State(initialValue: initialEngine)
        self.onDone = onDone
    }

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 18) {
                Picker(localized("引擎类型"), selection: $selectedEngine) {
                    ForEach(TouchGuideEngine.allCases) { engine in
                        Text(engine.rawValue).tag(engine)
                    }
                }
                .pickerStyle(.segmented)

                VStack(alignment: .leading, spacing: 10) {
                    HubSectionHeader(
                        title: "触屏操作说明",
                        subtitle: TouchControlsGuide.subtitleKey(for: selectedEngine),
                        symbol: "hand.tap"
                    )
                }
                .modifier(HubCard())

                VStack(alignment: .leading, spacing: 6) {
                    Label {
                        Text(LocalizedStringKey(TouchControlsGuide.tipTitleKey(for: selectedEngine)))
                            .font(.subheadline.weight(.semibold))
                            .foregroundColor(HubTheme.primary)
                    } icon: {
                        Image(systemName: "lightbulb.fill")
                            .foregroundColor(HubTheme.primary)
                    }
                    Text(LocalizedStringKey(TouchControlsGuide.tipBodyKey(for: selectedEngine)))
                        .font(.subheadline)
                        .foregroundColor(HubTheme.text)
                        .fixedSize(horizontal: false, vertical: true)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(16)
                .background(HubTheme.primaryChipBackground)
                .clipShape(RoundedRectangle(cornerRadius: 18, style: .continuous))

                Text("触屏手势 → 替代的基础操作")
                    .font(.footnote.weight(.semibold))
                    .foregroundColor(HubTheme.secondary)
                    .padding(.horizontal, 4)

                VStack(spacing: 12) {
                    ForEach(TouchControlsGuide.items(for: selectedEngine)) { item in
                        mappingCard(item)
                    }
                }
            }
            .padding(20)
            .frame(maxWidth: 700)
            .frame(maxWidth: .infinity)
        }
        .background(HubTheme.background.ignoresSafeArea())
        .navigationTitle(localized("触屏操作说明"))
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            ToolbarItem(placement: .confirmationAction) {
                if let onDone {
                    Button("完成", action: onDone)
                }
            }
        }
    }

    private func mappingCard(_ item: TouchControlItem) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 10) {
                Image(systemName: item.symbol)
                    .font(.system(size: 16, weight: .semibold))
                    .foregroundColor(item.emphasized ? HubTheme.primary : HubTheme.secondary)
                    .frame(width: 30, height: 30)
                    .background(item.emphasized ? HubTheme.primaryChipBackground : HubTheme.variant)
                    .clipShape(RoundedRectangle(cornerRadius: 9, style: .continuous))
                HubBadge(title: item.gesture, tone: item.emphasized ? .primary : .neutral)
                Spacer(minLength: 0)
            }
            Text("→ \(localized(item.replaces))")
                .font(.body.weight(.semibold))
                .foregroundColor(HubTheme.text)
                .fixedSize(horizontal: false, vertical: true)
            Text(LocalizedStringKey(item.detail))
                .font(.subheadline)
                .foregroundColor(HubTheme.secondary)
                .fixedSize(horizontal: false, vertical: true)
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(16)
        .background(HubTheme.surface)
        .overlay(
            RoundedRectangle(cornerRadius: 18, style: .continuous)
                .stroke(item.emphasized ? HubTheme.primary.opacity(0.35) : Color.clear, lineWidth: 1)
        )
        .clipShape(RoundedRectangle(cornerRadius: 18, style: .continuous))
    }
}
