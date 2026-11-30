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

enum TouchGestureAnimation: String, Equatable {
    case tapAndDrag
    case singleTap
    case twoFingerTap
    case blackEdgeRight
    case twoFingerSwipe
    case threeFingerTap
    case longPressSkip
    case floatingTools
    case closeCorner

    var staticPhase: Double {
        switch self {
        case .tapAndDrag: return 0.28
        case .singleTap: return 0.32
        case .twoFingerTap: return 0.36
        case .blackEdgeRight: return 0.36
        case .twoFingerSwipe: return 0.46
        case .threeFingerTap: return 0.44
        case .longPressSkip: return 0.66
        case .floatingTools: return 0.54
        case .closeCorner: return 0.42
        }
    }
}

struct TouchControlItem: Identifiable, Equatable {
    let id: String
    let animation: TouchGestureAnimation
    let action: String
    let gesture: String
    let hint: String?
    let emphasized: Bool

    init(
        id: String,
        animation: TouchGestureAnimation,
        action: String,
        gesture: String,
        hint: String? = nil,
        emphasized: Bool = false
    ) {
        self.id = id
        self.animation = animation
        self.action = action
        self.gesture = gesture
        self.hint = hint
        self.emphasized = emphasized
    }
}

enum TouchControlsGuide {
    static func items(for engine: TouchGuideEngine) -> [TouchControlItem] {
        switch engine {
        case .system35:
            return [
                TouchControlItem(
                    id: "s35_left",
                    animation: .tapAndDrag,
                    action: "左键",
                    gesture: "单指点拖"
                ),
                TouchControlItem(
                    id: "s35_right_two_finger",
                    animation: .twoFingerTap,
                    action: "右键",
                    gesture: "双指轻点",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s35_right_edge",
                    animation: .blackEdgeRight,
                    action: "右键",
                    gesture: "点击黑边",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s35_menu_three_finger",
                    animation: .threeFingerTap,
                    action: "菜单",
                    gesture: "三指轻点"
                ),
                TouchControlItem(
                    id: "s35_virtual_pad",
                    animation: .floatingTools,
                    action: "虚拟手柄",
                    gesture: "顶部手柄"
                ),
            ]
        case .system4:
            return [
                TouchControlItem(
                    id: "s4_left",
                    animation: .tapAndDrag,
                    action: "左键",
                    gesture: "单指点拖"
                ),
                TouchControlItem(
                    id: "s4_right_two_finger",
                    animation: .twoFingerTap,
                    action: "右键",
                    gesture: "双指轻点",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s4_right_edge",
                    animation: .blackEdgeRight,
                    action: "右键",
                    gesture: "点击黑边",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s4_wheel",
                    animation: .twoFingerSwipe,
                    action: "滚轮",
                    gesture: "双指滑动"
                ),
                TouchControlItem(
                    id: "s4_long_press",
                    animation: .longPressSkip,
                    action: "快进",
                    gesture: "长按 1 秒",
                    hint: "设置开启"
                ),
                TouchControlItem(
                    id: "s4_virtual_pad",
                    animation: .floatingTools,
                    action: "虚拟手柄",
                    gesture: "顶部手柄"
                ),
            ]
        case .legacySystem3:
            return [
                TouchControlItem(
                    id: "s3_left",
                    animation: .singleTap,
                    action: "确认",
                    gesture: "单指轻点"
                ),
                TouchControlItem(
                    id: "s3_right_two_finger",
                    animation: .twoFingerTap,
                    action: "右键",
                    gesture: "双指轻点",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s3_right_edge",
                    animation: .blackEdgeRight,
                    action: "右键",
                    gesture: "点击黑边",
                    emphasized: true
                ),
                TouchControlItem(
                    id: "s3_quit",
                    animation: .closeCorner,
                    action: "退出",
                    gesture: "右上角 ×"
                ),
            ]
        }
    }
}

struct TouchControlsGuideView: View {
    @State private var selectedEngine: TouchGuideEngine
    @State private var currentPage: Int = 0
    let onDone: (() -> Void)?
    @HubLocalizedText private var localized
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.colorScheme) private var colorScheme

    init(initialEngine: TouchGuideEngine = .system35, onDone: (() -> Void)? = nil) {
        _selectedEngine = State(initialValue: initialEngine)
        self.onDone = onDone
    }

    var body: some View {
        GeometryReader { proxy in
            let isCompactHeight = proxy.size.height < 430
            let stageHeight = min(224, max(136, proxy.size.height * (isCompactHeight ? 0.44 : 0.36)))
            let pagerHeight = stageHeight + (isCompactHeight ? 98 : 118)
            let items = TouchControlsGuide.items(for: selectedEngine)
            let safeIndex = min(max(currentPage, 0), max(0, items.count - 1))
            let engineBinding = Binding<TouchGuideEngine>(
                get: { selectedEngine },
                set: { next in
                    guard next != selectedEngine else { return }
                    currentPage = 0
                    selectedEngine = next
                }
            )

            ScrollView(showsIndicators: false) {
                VStack(spacing: isCompactHeight ? 12 : 18) {
                    Picker(localized("引擎类型"), selection: engineBinding) {
                        ForEach(TouchGuideEngine.allCases) { engine in
                            Text(engine.rawValue).tag(engine)
                        }
                    }
                    .pickerStyle(.segmented)
                    .padding(.horizontal, 16)

                    TabView(selection: $currentPage) {
                        ForEach(Array(items.enumerated()), id: \.element.id) { index, item in
                            heroPage(
                                item,
                                isActive: safeIndex == index,
                                stageHeight: stageHeight,
                                compact: isCompactHeight
                            )
                            .padding(.horizontal, 16)
                            .tag(index)
                        }
                    }
                    .tabViewStyle(.page(indexDisplayMode: .never))
                    .frame(height: pagerHeight)
                    .id(selectedEngine)

                    pagerControls(count: items.count, current: safeIndex)
                }
                .padding(.vertical, isCompactHeight ? 10 : 20)
                .frame(maxWidth: 520)
                .frame(maxWidth: .infinity)
                .frame(minHeight: proxy.size.height, alignment: isCompactHeight ? .top : .center)
            }
        }
        .background(HubTheme.background.ignoresSafeArea())
        .navigationTitle(localized("触屏操作说明"))
        .navigationBarTitleDisplayMode(.inline)
        .onChange(of: selectedEngine) { _ in
            currentPage = 0
        }
        .toolbar {
            ToolbarItem(placement: .confirmationAction) {
                if let onDone {
                    Button("完成", action: onDone)
                }
            }
        }
    }

    private func heroPage(_ item: TouchControlItem, isActive: Bool, stageHeight: CGFloat, compact: Bool) -> some View {
        VStack(spacing: compact ? 10 : 16) {
            TouchGestureStageView(
                kind: item.animation,
                isActive: isActive,
                reduceMotion: reduceMotion,
                isDark: colorScheme == .dark
            )
            .frame(height: stageHeight)
            .clipShape(RoundedRectangle(cornerRadius: 16, style: .continuous))

            VStack(spacing: compact ? 6 : 8) {
                Text(LocalizedStringKey(item.action))
                    .font(compact ? .headline : .title3.weight(.bold))
                    .foregroundColor(HubTheme.text)
                    .lineLimit(1)
                    .minimumScaleFactor(0.85)

                HStack(spacing: 6) {
                    Text(LocalizedStringKey(item.gesture))
                        .font(.caption.weight(item.emphasized ? .semibold : .medium))
                        .foregroundColor(item.emphasized ? HubTheme.primaryChip : HubTheme.secondary)
                        .padding(.horizontal, 12)
                        .padding(.vertical, 5)
                        .background(item.emphasized ? HubTheme.primaryChipBackground : HubTheme.variant)
                        .clipShape(Capsule())
                        .lineLimit(1)

                    if let hint = item.hint {
                        Text(LocalizedStringKey(hint))
                            .font(.caption2.weight(.medium))
                            .foregroundColor(HubTheme.secondary)
                            .padding(.horizontal, 9)
                            .padding(.vertical, 4)
                            .background(HubTheme.variant.opacity(0.75))
                            .clipShape(Capsule())
                            .lineLimit(1)
                    }
                }
            }
            .padding(.bottom, compact ? 2 : 4)
        }
        .padding(14)
        .frame(maxWidth: .infinity)
        .background(
            item.emphasized
                ? HubTheme.primaryChipBackground.opacity(colorScheme == .dark ? 0.38 : 0.44)
                : HubTheme.surface
        )
        .overlay(
            RoundedRectangle(cornerRadius: 24, style: .continuous)
                .stroke(
                    item.emphasized
                        ? HubTheme.primary.opacity(colorScheme == .dark ? 0.45 : 0.34)
                        : HubTheme.secondary.opacity(colorScheme == .dark ? 0.14 : 0.10),
                    lineWidth: 1
                )
        )
        .clipShape(RoundedRectangle(cornerRadius: 24, style: .continuous))
    }

    private func pagerControls(count: Int, current: Int) -> some View {
        HStack(spacing: 10) {
            Button {
                guard current > 0 else { return }
                withAnimation(.easeInOut(duration: 0.25)) {
                    currentPage = current - 1
                }
            } label: {
                Image(systemName: "chevron.left")
                    .font(.system(size: 13, weight: .semibold))
                    .foregroundColor(HubTheme.text)
                    .frame(width: 36, height: 36)
                    .background(HubTheme.variant)
                    .clipShape(Circle())
            }
            .buttonStyle(.plain)
            .opacity(current > 0 ? 1 : 0.28)
            .disabled(current <= 0)
            .accessibilityLabel(localized("上一页"))

            HStack(spacing: 2) {
                ForEach(0..<count, id: \.self) { idx in
                    let active = idx == current
                    Button {
                        withAnimation(.easeInOut(duration: 0.25)) {
                            currentPage = idx
                        }
                    } label: {
                        Capsule()
                            .fill(active ? HubTheme.primary : HubTheme.secondary.opacity(0.32))
                            .frame(width: active ? 20 : 6, height: 6)
                            .animation(.easeInOut(duration: 0.22), value: current)
                            .frame(minWidth: active ? 28 : 22, minHeight: 36)
                            .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel(String(format: localized("第 %lld / %lld 页"), Int64(idx + 1), Int64(count)))
                    .accessibilityAddTraits(active ? .isSelected : [])
                }
            }

            Button {
                guard current < count - 1 else { return }
                withAnimation(.easeInOut(duration: 0.25)) {
                    currentPage = current + 1
                }
            } label: {
                Image(systemName: "chevron.right")
                    .font(.system(size: 13, weight: .semibold))
                    .foregroundColor(HubTheme.text)
                    .frame(width: 36, height: 36)
                    .background(HubTheme.variant)
                    .clipShape(Circle())
            }
            .buttonStyle(.plain)
            .opacity(current < count - 1 ? 1 : 0.28)
            .disabled(current >= count - 1)
            .accessibilityLabel(localized("下一页"))
        }
    }
}

private struct TouchGestureStageView: View {
    let kind: TouchGestureAnimation
    let isActive: Bool
    let reduceMotion: Bool
    let isDark: Bool

    @State private var startDate = Date()
    private static let cycleSeconds: Double = 2.6

    var body: some View {
        TimelineView(.animation(minimumInterval: 1.0 / 60.0, paused: reduceMotion || !isActive)) { timeline in
            let phase: Double = {
                if reduceMotion || !isActive { return kind.staticPhase }
                let elapsed = max(0, timeline.date.timeIntervalSince(startDate))
                let raw = elapsed / Self.cycleSeconds
                return raw - floor(raw)
            }()
            Canvas { context, size in
                let palette = StagePalette(isDark: isDark)
                drawStage(context: &context, size: size, t: phase, p: palette)
            }
        }
        .onAppear {
            if isActive { startDate = Date() }
        }
        .onChange(of: isActive) { active in
            if active { startDate = Date() }
        }
    }

    private struct StagePalette {
        let stageBg: Color
        let screenFill: Color
        let screenBorder: Color
        let blackBar: Color
        let subtleUi: Color
        let subtleUiStrong: Color
        let accent: Color
        let mouseBg: Color
        let mouseOutline: Color

        init(isDark: Bool) {
            if isDark {
                stageBg = Color(red: 0.07, green: 0.08, blue: 0.11)
                screenFill = Color(red: 0.11, green: 0.13, blue: 0.18)
                screenBorder = Color.white.opacity(0.16)
                blackBar = Color(red: 0.03, green: 0.04, blue: 0.06)
                subtleUi = Color.white.opacity(0.14)
                subtleUiStrong = Color.white.opacity(0.30)
                accent = Color(red: 0.66, green: 0.71, blue: 1.0)
                mouseBg = Color(red: 0.09, green: 0.11, blue: 0.15).opacity(0.92)
                mouseOutline = Color.white.opacity(0.55)
            } else {
                stageBg = Color(red: 0.92, green: 0.94, blue: 0.97)
                screenFill = Color.white
                screenBorder = Color(red: 0.08, green: 0.10, blue: 0.16).opacity(0.11)
                blackBar = Color(red: 0.12, green: 0.14, blue: 0.19)
                subtleUi = Color(red: 0.10, green: 0.13, blue: 0.21).opacity(0.11)
                subtleUiStrong = Color(red: 0.10, green: 0.13, blue: 0.21).opacity(0.24)
                accent = Color(red: 0.25, green: 0.32, blue: 0.71)
                mouseBg = Color.white.opacity(0.94)
                mouseOutline = Color(red: 0.17, green: 0.20, blue: 0.29).opacity(0.58)
            }
        }
    }

    private enum MouseHighlight {
        case none, left, right, wheel
    }

    private func clamp01(_ v: Double) -> Double { min(1, max(0, v)) }
    private func seg(_ t: Double, _ a: Double, _ b: Double) -> Double {
        b <= a ? 0 : clamp01((t - a) / (b - a))
    }
    private func easeOut(_ x: Double) -> Double { 1 - pow(1 - clamp01(x), 3) }
    private func easeInOut(_ x: Double) -> Double {
        let c = clamp01(x)
        return c < 0.5 ? 4 * c * c * c : 1 - pow(-2 * c + 2, 3) / 2
    }
    private func pulse(_ t: Double, _ a: Double, _ b: Double) -> Double {
        let s = seg(t, a, b)
        return (s <= 0 || s >= 1) ? 0 : sin(s * .pi)
    }

    private func drawStage(context: inout GraphicsContext, size: CGSize, t: Double, p: StagePalette) {
        let w = size.width
        let h = size.height
        guard w > 0, h > 0 else { return }

        let u = min(w / 180, h / 112)
        let stageRect = CGRect(origin: .zero, size: size)
        context.fill(Path(roundedRect: stageRect, cornerRadius: 14 * u, style: .continuous), with: .color(p.stageBg))

        // Centered 16:10 miniature device screen inside the Hero Stage
        let targetW = min(w * 0.84, h * 0.78 * 1.62)
        let targetH = targetW / 1.62
        let screen = CGRect(x: (w - targetW) / 2, y: (h - targetH) / 2, width: targetW, height: targetH)

        switch kind {
        case .tapAndDrag:
            drawTapAndDrag(context: &context, screen: screen, u: u, t: t, p: p)
        case .singleTap:
            drawSingleTap(context: &context, screen: screen, u: u, t: t, p: p)
        case .twoFingerTap:
            drawTwoFingerTap(context: &context, screen: screen, u: u, t: t, p: p)
        case .blackEdgeRight:
            drawBlackEdgeRight(context: &context, screen: screen, u: u, t: t, p: p)
        case .twoFingerSwipe:
            drawTwoFingerSwipe(context: &context, screen: screen, u: u, t: t, p: p)
        case .threeFingerTap:
            drawThreeFingerTap(context: &context, screen: screen, u: u, t: t, p: p)
        case .longPressSkip:
            drawLongPressSkip(context: &context, screen: screen, u: u, t: t, p: p)
        case .floatingTools:
            drawFloatingTools(context: &context, screen: screen, u: u, t: t, p: p)
        case .closeCorner:
            drawCloseCorner(context: &context, screen: screen, u: u, t: t, p: p)
        }
    }

    private func drawStandardScreen(context: inout GraphicsContext, screen: CGRect, u: CGFloat, p: StagePalette, dialogHint: Bool = true) {
        let framePath = Path(roundedRect: screen, cornerRadius: 9 * u, style: .continuous)
        context.fill(framePath, with: .color(p.screenFill))
        if dialogHint {
            let dlg = CGRect(
                x: screen.minX + screen.width * 0.08,
                y: screen.maxY - screen.height * 0.24,
                width: screen.width * 0.84,
                height: screen.height * 0.16
            )
            context.fill(Path(roundedRect: dlg, cornerRadius: 3.2 * u, style: .continuous), with: .color(p.subtleUi))
        }
        context.stroke(framePath, with: .color(p.screenBorder), lineWidth: 1 * u)
    }

    private func drawLetterboxScreen(context: inout GraphicsContext, screen: CGRect, u: CGFloat, p: StagePalette, barGlow: Double) -> CGRect {
        let framePath = Path(roundedRect: screen, cornerRadius: 9 * u, style: .continuous)
        context.fill(framePath, with: .color(p.blackBar))

        let barW = screen.width * 0.22
        let inner = CGRect(x: screen.minX + barW, y: screen.minY + 1 * u, width: screen.width - barW * 2, height: screen.height - 2 * u)
        context.fill(Path(inner), with: .color(p.screenFill))

        let dlg = CGRect(
            x: inner.minX + inner.width * 0.10,
            y: inner.maxY - inner.height * 0.25,
            width: inner.width * 0.80,
            height: inner.height * 0.16
        )
        context.fill(Path(roundedRect: dlg, cornerRadius: 2.8 * u, style: .continuous), with: .color(p.subtleUi))

        if barGlow > 0.01 {
            var clipped = context
            clipped.clip(to: framePath)
            let rightBar = CGRect(x: inner.maxX, y: screen.minY, width: screen.maxX - inner.maxX, height: screen.height)
            clipped.fill(Path(rightBar), with: .color(p.accent.opacity(0.26 * barGlow)))
        }

        context.stroke(framePath, with: .color(p.screenBorder), lineWidth: 1 * u)
        return inner
    }

    private func drawFinger(context: inout GraphicsContext, at pt: CGPoint, press: Double, ripple: Double, alpha: Double, u: CGFloat, p: StagePalette) {
        let a = clamp01(alpha)
        guard a > 0.01 else { return }
        let pr = clamp01(press)

        if ripple > 0.01 && ripple < 0.99 {
            let r = CGFloat(7 + 16 * easeOut(ripple)) * u
            let ra = a * 0.68 * pow(1 - ripple, 1.4)
            let ring = Path(ellipseIn: CGRect(x: pt.x - r, y: pt.y - r, width: r * 2, height: r * 2))
            context.stroke(ring, with: .color(p.accent.opacity(ra)), lineWidth: CGFloat(1.8 - 0.9 * ripple) * u)
        }

        let haloR = CGFloat(11.2 - 1.2 * pr) * u
        let halo = Path(ellipseIn: CGRect(x: pt.x - haloR, y: pt.y - haloR, width: haloR * 2, height: haloR * 2))
        context.fill(halo, with: .color(p.accent.opacity(a * (0.18 + 0.16 * pr))))

        let coreR = CGFloat(6.0 - 0.8 * pr) * u
        let core = Path(ellipseIn: CGRect(x: pt.x - coreR, y: pt.y - coreR, width: coreR * 2, height: coreR * 2))
        context.fill(core, with: .color(p.accent.opacity(a * 0.96)))

        let rimR = coreR - 0.6 * u
        let rim = Path(ellipseIn: CGRect(x: pt.x - rimR, y: pt.y - rimR, width: rimR * 2, height: rimR * 2))
        context.stroke(rim, with: .color(Color.white.opacity(a * 0.92)), lineWidth: 1.4 * u)
    }

    private func drawMicroMouse(context: inout GraphicsContext, center: CGPoint, highlight: MouseHighlight, intensity: Double, u: CGFloat, p: StagePalette) {
        let mw: CGFloat = 15 * u
        let mh: CGFloat = 21.5 * u
        let mr: CGFloat = 7 * u
        let rect = CGRect(x: center.x - mw / 2, y: center.y - mh / 2, width: mw, height: mh)
        let bodyPath = Path(roundedRect: rect, cornerRadius: mr, style: .continuous)

        if intensity > 0.05 {
            let glowRect = rect.insetBy(dx: -2.2 * u, dy: -2.2 * u)
            context.fill(
                Path(roundedRect: glowRect, cornerRadius: mr + 2.2 * u, style: .continuous),
                with: .color(p.accent.opacity(0.20 * intensity))
            )
        }

        context.fill(bodyPath, with: .color(p.mouseBg))

        let splitY = rect.minY + mh * 0.44
        if highlight == .left || highlight == .right {
            var clipped = context
            clipped.clip(to: bodyPath)
            let quad = highlight == .left
                ? CGRect(x: rect.minX, y: rect.minY, width: mw / 2, height: splitY - rect.minY)
                : CGRect(x: center.x, y: rect.minY, width: mw / 2, height: splitY - rect.minY)
            clipped.fill(Path(quad), with: .color(p.accent.opacity(0.30 + 0.70 * intensity)))
        }

        let borderColor = intensity > 0.2 ? p.accent.opacity(0.65 + 0.35 * intensity) : p.mouseOutline
        context.stroke(bodyPath, with: .color(borderColor), lineWidth: 1.2 * u)

        var lines = Path()
        lines.move(to: CGPoint(x: rect.minX + 0.5 * u, y: splitY))
        lines.addLine(to: CGPoint(x: rect.maxX - 0.5 * u, y: splitY))
        lines.move(to: CGPoint(x: center.x, y: rect.minY + 0.5 * u))
        lines.addLine(to: CGPoint(x: center.x, y: splitY))
        context.stroke(lines, with: .color(borderColor), lineWidth: 1.05 * u)

        if highlight == .wheel {
            let wheelRect = CGRect(x: center.x - 1.5 * u, y: rect.minY + 2.5 * u, width: 3 * u, height: 5.5 * u)
            context.fill(
                Path(roundedRect: wheelRect, cornerRadius: 1.5 * u, style: .continuous),
                with: .color(p.accent.opacity(0.45 + 0.55 * intensity))
            )
        }
    }

    private func drawTapAndDrag(context: inout GraphicsContext, screen: CGRect, u: CGFloat, t: Double, p: StagePalette) {
        drawStandardScreen(context: &context, screen: screen, u: u, p: p)
        let sx = screen.minX + screen.width * 0.26
        let sy = screen.minY + screen.height * 0.58
        let ex = screen.minX + screen.width * 0.66
        let ey = screen.minY + screen.height * 0.40

        let move = easeInOut(seg(t, 0.38, 0.78))
        let moveF = CGFloat(move)
        let arcLift = CGFloat(sin(move * .pi))
        let fx = sx + (ex - sx) * moveF
        let fy = sy + (ey - sy) * moveF - arcLift * screen.height * 0.08
        let alpha = easeOut(seg(t, 0.0, 0.10)) * (1 - seg(t, 0.82, 0.96))
        let press = t < 0.38 ? pulse(t, 0.06, 0.34) : 0.75 * (1 - seg(t, 0.78, 0.88))
        let ripple = seg(t, 0.14, 0.40)
        let clickGlow = pulse(t, 0.12, 0.42)

        if move > 0.03 {
            var trail = Path()
            trail.move(to: CGPoint(x: sx, y: sy))
            let ctrl = CGPoint(x: (sx + fx) / 2, y: (sy + fy) / 2 - arcLift * screen.height * 0.06)
            trail.addQuadCurve(to: CGPoint(x: fx, y: fy), control: ctrl)
            context.stroke(
                trail,
                with: .color(p.accent.opacity(0.48 * alpha)),
                style: StrokeStyle(lineWidth: 2 * u, lineCap: .round, dash: [3.2 * u, 3.2 * u])
            )
        }

        drawMicroMouse(context: &context, center: CGPoint(x: screen.maxX - 15 * u, y: screen.minY + 17 * u), highlight: .left, intensity: clickGlow, u: u, p: p)
        drawFinger(context: &context, at: CGPoint(x: fx, y: fy), press: press, ripple: ripple, alpha: alpha, u: u, p: p)
    }

    private func drawSingleTap(context: inout GraphicsContext, screen: CGRect, u: CGFloat, t: Double, p: StagePalette) {
        drawStandardScreen(context: &context, screen: screen, u: u, p: p, dialogHint: false)
        let press = pulse(t, 0.10, 0.42)
        let pressF = CGFloat(press)
        let ripple = seg(t, 0.18, 0.56)
        let alpha = easeOut(seg(t, 0.02, 0.14)) * (1 - seg(t, 0.72, 0.90))

        let bw = screen.width * 0.42 * (1 - 0.06 * pressF)
        let bh = screen.height * 0.24 * (1 - 0.06 * pressF)
        let cx = screen.minX + screen.width * 0.44
        let cy = screen.minY + screen.height * 0.54
        let btnRect = CGRect(x: cx - bw / 2, y: cy - bh / 2, width: bw, height: bh)
        let btnPath = Path(roundedRect: btnRect, cornerRadius: 5.5 * u, style: .continuous)
        context.fill(btnPath, with: .color(press > 0.1 ? p.accent.opacity(0.16 + 0.18 * press) : p.subtleUi))
        context.stroke(btnPath, with: .color(press > 0.1 ? p.accent.opacity(0.65 * press) : p.screenBorder), lineWidth: 1 * u)

        drawMicroMouse(context: &context, center: CGPoint(x: screen.maxX - 15 * u, y: screen.minY + 17 * u), highlight: .left, intensity: press, u: u, p: p)
        drawFinger(context: &context, at: CGPoint(x: cx, y: cy), press: press, ripple: ripple, alpha: alpha, u: u, p: p)
    }

    private func drawTwoFingerTap(context: inout GraphicsContext, screen: CGRect, u: CGFloat, t: Double, p: StagePalette) {
        drawStandardScreen(context: &context, screen: screen, u: u, p: p)
        let alpha = easeOut(seg(t, 0.02, 0.12)) * (1 - seg(t, 0.74, 0.92))
        let p1 = pulse(t, 0.08, 0.46)
        let p2 = pulse(t, 0.12, 0.50)
        let r1 = seg(t, 0.16, 0.56)
        let r2 = seg(t, 0.20, 0.60)
        let glow = pulse(t, 0.16, 0.60)

        let pt1 = CGPoint(x: screen.minX + screen.width * 0.34, y: screen.minY + screen.height * 0.56)
        let pt2 = CGPoint(x: screen.minX + screen.width * 0.56, y: screen.minY + screen.height * 0.46)

        drawMicroMouse(context: &context, center: CGPoint(x: screen.maxX - 15 * u, y: screen.minY + 17 * u), highlight: .right, intensity: glow, u: u, p: p)
        drawFinger(context: &context, at: pt1, press: p1, ripple: r1, alpha: alpha, u: u, p: p)
        drawFinger(context: &context, at: pt2, press: p2, ripple: r2, alpha: alpha, u: u, p: p)
    }

    private func drawBlackEdgeRight(context: inout GraphicsContext, screen: CGRect, u: CGFloat, t: Double, p: StagePalette) {
        let glow = pulse(t, 0.16, 0.60)
        let inner = drawLetterboxScreen(context: &context, screen: screen, u: u, p: p, barGlow: glow)
        let alpha = easeOut(seg(t, 0.02, 0.12)) * (1 - seg(t, 0.74, 0.92))
        let press = pulse(t, 0.10, 0.46)
        let ripple = seg(t, 0.18, 0.60)

        let pt = CGPoint(x: (inner.maxX + screen.maxX) / 2, y: screen.midY + screen.height * 0.04)
        drawMicroMouse(context: &context, center: CGPoint(x: inner.maxX - 14 * u, y: inner.minY + 16 * u), highlight: .right, intensity: glow, u: u, p: p)
        drawFinger(context: &context, at: pt, press: press, ripple: ripple, alpha: alpha, u: u, p: p)
    }

    private func drawTwoFingerSwipe(context: inout GraphicsContext, screen: CGRect, u: CGFloat, t: Double, p: StagePalette) {
        drawStandardScreen(context: &context, screen: screen, u: u, p: p, dialogHint: false)

        let up = easeInOut(seg(t, 0.14, 0.48))
        let down = easeInOut(seg(t, 0.52, 0.84))
        let travel = CGFloat(up - down)
        let alpha = easeOut(seg(t, 0.02, 0.12)) * (1 - seg(t, 0.86, 0.97))
        let wheelGlow = max(pulse(t, 0.14, 0.48), pulse(t, 0.52, 0.84))

        let framePath = Path(roundedRect: screen, cornerRadius: 9 * u, style: .continuous)
        var clipped = context
        clipped.clip(to: framePath)
        let scrollOffset: CGFloat = -travel * 15 * u
        for i in 0..<5 {
            let rowY = screen.minY + (11 + CGFloat(i) * 14) * u + scrollOffset
            let barW = screen.width * (i % 2 == 0 ? 0.54 : 0.40)
            let rowRect = CGRect(x: screen.minX + 11 * u, y: rowY, width: barW, height: 5.4 * u)
            clipped.fill(
                Path(roundedRect: rowRect, cornerRadius: 2.7 * u, style: .continuous),
                with: .color(i == 2 ? p.accent.opacity(0.26) : p.subtleUi)
            )
        }

        let yStart = screen.minY + screen.height * 0.68
        let yEnd = screen.minY + screen.height * 0.30
        let fy = yStart + (yEnd - yStart) * travel
        let cx = screen.minX + screen.width * 0.45
        let dx: CGFloat = 12 * u

        var rails = Path()
        rails.move(to: CGPoint(x: cx - dx, y: yStart))
        rails.addLine(to: CGPoint(x: cx - dx, y: fy))
        rails.move(to: CGPoint(x: cx + dx, y: yStart))
        rails.addLine(to: CGPoint(x: cx + dx, y: fy))
        context.stroke(rails, with: .color(p.accent.opacity(0.32 * alpha)), style: StrokeStyle(lineWidth: 1.7 * u, lineCap: .round))

        drawMicroMouse(context: &context, center: CGPoint(x: screen.maxX - 15 * u, y: screen.minY + 17 * u), highlight: .wheel, intensity: wheelGlow, u: u, p: p)
        drawFinger(context: &context, at: CGPoint(x: cx - dx, y: fy), press: 0.7, ripple: 0, alpha: alpha, u: u, p: p)
        drawFinger(context: &context, at: CGPoint(x: cx + dx, y: fy), press: 0.7, ripple: 0, alpha: alpha, u: u, p: p)
    }

    private func drawThreeFingerTap(context: inout GraphicsContext, screen: CGRect, u: CGFloat, t: Double, p: StagePalette) {
        drawStandardScreen(context: &context, screen: screen, u: u, p: p, dialogHint: false)
        let alpha = easeOut(seg(t, 0.02, 0.12)) * (1 - seg(t, 0.76, 0.92))
        let press = pulse(t, 0.08, 0.38)
        let ripple = seg(t, 0.16, 0.48)

        let pt1 = CGPoint(x: screen.minX + screen.width * 0.20, y: screen.minY + screen.height * 0.60)
        let pt2 = CGPoint(x: screen.minX + screen.width * 0.34, y: screen.minY + screen.height * 0.46)
        let pt3 = CGPoint(x: screen.minX + screen.width * 0.48, y: screen.minY + screen.height * 0.58)

        let menuVis = easeOut(seg(t, 0.24, 0.42)) * (1 - seg(t, 0.78, 0.94))
        if menuVis > 0.02 {
            let scale = CGFloat(0.82 + 0.18 * menuVis)
            let mw = 38 * u * scale
            let mh = 38 * u * scale
            let rect = CGRect(x: screen.maxX - 26 * u - mw / 2, y: screen.midY - mh / 2, width: mw, height: mh)
            let path = Path(roundedRect: rect, cornerRadius: 6.5 * u, style: .continuous)
            context.fill(path, with: .color(p.mouseBg.opacity(menuVis)))
            context.stroke(path, with: .color(p.accent.opacity(0.72 * menuVis)), lineWidth: 1.2 * u)

            for i in 0..<3 {
                let ly = rect.minY + (9 + CGFloat(i) * 10) * u
                let insetR: CGFloat = (i == 1 ? 10.5 : 6) * u
                let lineRect = CGRect(x: rect.minX + 6 * u, y: ly, width: max(4, rect.width - 6 * u - insetR), height: 3.6 * u)
                context.fill(
                    Path(roundedRect: lineRect, cornerRadius: 1.8 * u, style: .continuous),
                    with: .color(i == 0 ? p.accent.opacity(0.85 * menuVis) : p.subtleUiStrong.opacity(menuVis))
                )
            }
        }

        drawFinger(context: &context, at: pt1, press: press, ripple: ripple, alpha: alpha, u: u, p: p)
        drawFinger(context: &context, at: pt2, press: press, ripple: ripple, alpha: alpha, u: u, p: p)
        drawFinger(context: &context, at: pt3, press: press, ripple: ripple, alpha: alpha, u: u, p: p)
    }

    private func drawLongPressSkip(context: inout GraphicsContext, screen: CGRect, u: CGFloat, t: Double, p: StagePalette) {
        drawStandardScreen(context: &context, screen: screen, u: u, p: p)
        let pt = CGPoint(x: screen.minX + screen.width * 0.34, y: screen.minY + screen.height * 0.50)
        let alpha = easeOut(seg(t, 0.02, 0.12)) * (1 - seg(t, 0.86, 0.97))
        let holdProgress = easeOut(seg(t, 0.14, 0.58))
        let triggerRipple = seg(t, 0.56, 0.84)

        if holdProgress > 0.01 {
            let r: CGFloat = 15.5 * u
            let track = Path(ellipseIn: CGRect(x: pt.x - r, y: pt.y - r, width: r * 2, height: r * 2))
            context.stroke(track, with: .color(p.subtleUi.opacity(alpha)), lineWidth: 2.3 * u)

            var arc = Path()
            arc.addArc(
                center: pt,
                radius: r,
                startAngle: .degrees(-90),
                endAngle: .degrees(-90 + 360 * holdProgress),
                clockwise: false
            )
            context.stroke(arc, with: .color(p.accent.opacity(0.92 * alpha)), style: StrokeStyle(lineWidth: 2.5 * u, lineCap: .round))
        }

        let ffVis = easeOut(seg(t, 0.54, 0.66)) * (1 - seg(t, 0.84, 0.96))
        if ffVis > 0.02 {
            let shift = CGFloat(seg(t, 0.54, 0.92) * 9) * u
            for idx in 0..<2 {
                let cx = screen.minX + screen.width * 0.64 + CGFloat(idx) * 10 * u + shift
                let cy = screen.minY + screen.height * 0.48
                var chev = Path()
                chev.move(to: CGPoint(x: cx - 3.4 * u, y: cy - 6 * u))
                chev.addLine(to: CGPoint(x: cx + 3.4 * u, y: cy))
                chev.addLine(to: CGPoint(x: cx - 3.4 * u, y: cy + 6 * u))
                context.stroke(
                    chev,
                    with: .color(p.accent.opacity((idx == 1 ? 0.95 : 0.65) * ffVis)),
                    style: StrokeStyle(lineWidth: 2.4 * u, lineCap: .round, lineJoin: .round)
                )
            }
        }

        drawFinger(context: &context, at: pt, press: 0.9, ripple: triggerRipple, alpha: alpha, u: u, p: p)
    }

    private func drawFloatingTools(context: inout GraphicsContext, screen: CGRect, u: CGFloat, t: Double, p: StagePalette) {
        drawStandardScreen(context: &context, screen: screen, u: u, p: p, dialogHint: false)

        let pillCenter = CGPoint(x: screen.midX, y: screen.minY + 11 * u)
        let tapGlow = pulse(t, 0.10, 0.42)
        let pillRect = CGRect(x: pillCenter.x - 14.5 * u, y: pillCenter.y - 5.5 * u, width: 29 * u, height: 11 * u)
        let pillPath = Path(roundedRect: pillRect, cornerRadius: 5.5 * u, style: .continuous)
        context.fill(pillPath, with: .color(p.accent.opacity(0.22 + 0.65 * tapGlow)))
        context.stroke(pillPath, with: .color(p.accent.opacity(0.85)), lineWidth: 1.1 * u)

        let padVis = easeOut(seg(t, 0.26, 0.44)) * (1 - seg(t, 0.80, 0.94))
        if padVis > 0.02 {
            let scale = CGFloat(0.80 + 0.20 * padVis)
            let dCx = screen.minX + 23 * u
            let dCy = screen.maxY - 19 * u
            let arm = 9.5 * u * scale
            let thick: CGFloat = 3.6 * u
            context.fill(
                Path(roundedRect: CGRect(x: dCx - arm, y: dCy - thick / 2, width: arm * 2, height: thick), cornerRadius: 1.8 * u, style: .continuous),
                with: .color(p.subtleUiStrong.opacity(padVis))
            )
            context.fill(
                Path(roundedRect: CGRect(x: dCx - thick / 2, y: dCy - arm, width: thick, height: arm * 2), cornerRadius: 1.8 * u, style: .continuous),
                with: .color(p.subtleUiStrong.opacity(padVis))
            )

            let rCx = screen.maxX - 21 * u
            let rCy = screen.maxY - 19 * u
            let rRad = 9 * u * scale
            let rCircle = Path(ellipseIn: CGRect(x: rCx - rRad, y: rCy - rRad, width: rRad * 2, height: rRad * 2))
            context.fill(rCircle, with: .color(p.accent.opacity(0.28 * padVis)))
            context.stroke(rCircle, with: .color(p.accent.opacity(0.90 * padVis)), lineWidth: 1.3 * u)
            context.draw(
                Text("R").font(.system(size: 8.5 * u, weight: .bold)).foregroundColor(p.accent.opacity(padVis)),
                at: CGPoint(x: rCx, y: rCy)
            )
        }

        let fingerAlpha = easeOut(seg(t, 0.02, 0.12)) * (1 - seg(t, 0.50, 0.66))
        drawFinger(context: &context, at: pillCenter, press: tapGlow, ripple: seg(t, 0.16, 0.48), alpha: fingerAlpha, u: u, p: p)
    }

    private func drawCloseCorner(context: inout GraphicsContext, screen: CGRect, u: CGFloat, t: Double, p: StagePalette) {
        drawStandardScreen(context: &context, screen: screen, u: u, p: p)

        let btnCenter = CGPoint(x: screen.maxX - 13 * u, y: screen.minY + 13 * u)
        let tapGlow = pulse(t, 0.12, 0.48)
        let btnR: CGFloat = 7.2 * u
        let btnPath = Path(ellipseIn: CGRect(x: btnCenter.x - btnR, y: btnCenter.y - btnR, width: btnR * 2, height: btnR * 2))
        context.fill(btnPath, with: .color(p.accent.opacity(0.18 + 0.65 * tapGlow)))
        context.stroke(btnPath, with: .color(p.accent.opacity(0.85)), lineWidth: 1.2 * u)

        var cross = Path()
        cross.move(to: CGPoint(x: btnCenter.x - 2.9 * u, y: btnCenter.y - 2.9 * u))
        cross.addLine(to: CGPoint(x: btnCenter.x + 2.9 * u, y: btnCenter.y + 2.9 * u))
        cross.move(to: CGPoint(x: btnCenter.x + 2.9 * u, y: btnCenter.y - 2.9 * u))
        cross.addLine(to: CGPoint(x: btnCenter.x - 2.9 * u, y: btnCenter.y + 2.9 * u))
        context.stroke(
            cross,
            with: .color(tapGlow > 0.35 ? Color.white : p.accent),
            style: StrokeStyle(lineWidth: 1.5 * u, lineCap: .round)
        )

        let alpha = easeOut(seg(t, 0.02, 0.12)) * (1 - seg(t, 0.72, 0.90))
        drawFinger(context: &context, at: btnCenter, press: tapGlow, ripple: seg(t, 0.18, 0.56), alpha: alpha, u: u, p: p)
    }
}
