import SwiftUI
import UIKit
import UniformTypeIdentifiers

struct OnboardingView: View {
    let onComplete: (Bool) -> Void

    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @HubLocalizedText private var localized
    @AppStorage(HubLanguage.storageKey) private var language = HubLanguage.system.rawValue

    @State private var flow = OnboardingFlowState()
    @State private var didHydrate = false
    @State private var navigatingBackward = false
    @State private var welcomeStartDate = Date()
    @State private var welcomeFinished = false
    @State private var welcomeRunToken = 0
    @State private var showingSyncPicker = false
    @State private var pickerAdvancesOnSuccess = true
    @State private var syncAlertMessage: String?
    @State private var advanceAfterSyncAlert = false

    var body: some View {
        VStack(spacing: 0) {
            header
                .padding(.horizontal, 24)
                .padding(.top, 16)
                .padding(.bottom, 8)
                .frame(maxWidth: 620)
                .frame(maxWidth: .infinity)

            GeometryReader { proxy in
                ScrollViewReader { scrollProxy in
                    ScrollView {
                        VStack(spacing: 0) {
                            Color.clear
                                .frame(height: 0)
                                .id("onboardingTop")

                            ZStack {
                                pageContent
                                    .id(flow.step)
                                    .transition(pageTransition)
                            }
                        }
                        .padding(.horizontal, 24)
                        .padding(.vertical, 20)
                        .frame(maxWidth: 620)
                        .frame(maxWidth: .infinity, minHeight: proxy.size.height, alignment: .center)
                    }
                    .onChange(of: flow.step) { newStep in
                        scrollProxy.scrollTo("onboardingTop", anchor: .top)
                        if newStep == .welcome {
                            restartWelcomeAnimation()
                        }
                    }
                }
            }

            bottomBar
                .padding(.horizontal, 24)
                .padding(.top, 8)
                .padding(.bottom, 12)
                .frame(maxWidth: 620)
                .frame(maxWidth: .infinity)
        }
        .background(HubTheme.background.ignoresSafeArea())
        .onAppear {
            if !didHydrate {
                didHydrate = true
                flow = OnboardingFlowState(
                    syncFolderName: SaveSyncFolder.displayName,
                    onlineInstallEnabled: OnlineInstall.enabled
                )
            }
            restartWelcomeAnimation()
        }
        .onChange(of: reduceMotion) { reduced in
            if reduced {
                welcomeFinished = true
            }
        }
        .task(id: welcomeRunToken) {
            guard flow.step == .welcome else { return }
            if reduceMotion {
                welcomeFinished = true
                return
            }
            try? await Task.sleep(nanoseconds: 1_850_000_000)
            if !Task.isCancelled && flow.step == .welcome {
                welcomeFinished = true
            }
        }
        .fileImporter(isPresented: $showingSyncPicker, allowedContentTypes: [.folder], allowsMultipleSelection: false) { result in
            switch result {
            case .success(let urls):
                guard let url = urls.first else { return }
                configureSyncFolder(url, advanceOnSuccess: pickerAdvancesOnSuccess)
            case .failure(let error):
                advanceAfterSyncAlert = false
                syncAlertMessage = error.localizedDescription
            }
        }
        .alert("免责声明与使用条款", isPresented: $flow.showingOnlineDisclaimer) {
            Button("取消", role: .cancel) { flow.cancelOnlineDisclaimer() }
            Button("已阅读并同意") { flow.acceptOnlineDisclaimer() }
        } message: {
            Text(LocalizedStringKey(OnlineInstall.disclaimer))
        }
        .alert(
            "存档同步",
            isPresented: Binding(get: { syncAlertMessage != nil }, set: { if !$0 { dismissSyncAlert() } })
        ) {
            Button("好", role: .cancel) { dismissSyncAlert() }
        } message: {
            Text(syncAlertMessage ?? "")
        }
    }

    private var header: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 12) {
                Text(localized("初始设置 · %lld / %lld", flow.step.stepNumber, OnboardingStep.totalCount))
                    .font(.subheadline.weight(.medium))
                    .foregroundColor(HubTheme.primary)
                Spacer()
                languageMenu
            }
            GeometryReader { geometry in
                ZStack(alignment: .leading) {
                    Capsule()
                        .fill(HubTheme.variant)
                    Capsule()
                        .fill(HubTheme.primary)
                        .frame(width: geometry.size.width * CGFloat(flow.step.progress))
                        .animation(reduceMotion ? nil : .easeInOut(duration: 0.25), value: flow.step)
                }
            }
            .frame(height: 8)
            .accessibilityHidden(true)
        }
    }

    private var languageMenu: some View {
        Menu {
            Picker("应用语言", selection: $language) {
                ForEach(HubLanguage.allCases) { option in
                    Text(LocalizedStringKey(option.title)).tag(option.rawValue)
                }
            }
        } label: {
            HStack(spacing: 4) {
                Image(systemName: "globe")
                    .font(.subheadline)
                Text(LocalizedStringKey((HubLanguage(rawValue: language) ?? .system).title))
                    .font(.caption.weight(.medium))
            }
            .foregroundColor(HubTheme.secondary)
            .padding(.horizontal, 10)
            .padding(.vertical, 6)
            .background(HubTheme.surface)
            .clipShape(Capsule())
        }
        .accessibilityLabel("应用语言")
    }

    private var pageTransition: AnyTransition {
        guard !reduceMotion else { return .identity }
        let insertionOffset: CGFloat = navigatingBackward ? -20 : 20
        let removalOffset: CGFloat = navigatingBackward ? 20 : -20
        return .asymmetric(
            insertion: .opacity.combined(with: .offset(x: insertionOffset)),
            removal: .opacity.combined(with: .offset(x: removalOffset))
        )
    }

    @ViewBuilder
    private var pageContent: some View {
        switch flow.step {
        case .welcome:
            welcomePage
        case .saveSync:
            saveSyncPage
        case .onlineInstall:
            onlineInstallPage
        }
    }

    private var welcomePage: some View {
        TimelineView(.animation(minimumInterval: nil, paused: welcomeFinished || reduceMotion)) { context in
            let playTime: Double = (welcomeFinished || reduceMotion)
                ? OnboardingWelcomeTimeline.durationMs
                : min(
                    OnboardingWelcomeTimeline.durationMs,
                    max(0, context.date.timeIntervalSince(welcomeStartDate) * 1000.0)
                )
            let titleReveal = OnboardingWelcomeTimeline.titleReveal(at: playTime)
            let subtitleReveal = OnboardingWelcomeTimeline.subtitleReveal(at: playTime)

            VStack(spacing: 0) {
                OnboardingWelcomeIcon(playTime: playTime)
                    .padding(.bottom, 8)

                Text("欢迎使用 AliceHub")
                    .font(.title.weight(.semibold))
                    .foregroundColor(HubTheme.text)
                    .multilineTextAlignment(.center)
                    .accessibilityAddTraits(.isHeader)
                    .opacity(titleReveal.opacity)
                    .offset(y: CGFloat(titleReveal.offsetY))

                Text("在 iOS 设备上游玩 AliceSoft 的游戏。只需几步即可完成设置。")
                    .font(.body)
                    .foregroundColor(HubTheme.secondary)
                    .multilineTextAlignment(.center)
                    .fixedSize(horizontal: false, vertical: true)
                    .padding(.top, 10)
                    .padding(.bottom, 22)
                    .opacity(subtitleReveal.opacity)
                    .offset(y: CGFloat(subtitleReveal.offsetY))
            }
            .frame(maxWidth: .infinity)
        }
    }

    private var saveSyncPage: some View {
        VStack(alignment: .leading, spacing: 0) {
            OnboardingPageIcon(symbol: "icloud")
                .padding(.bottom, 14)

            OnboardingHeading(
                title: "存档同步",
                subtitle: "在“文件”中选择一个同步文件夹（例如 iCloud 云盘），之后也可以在设置中更改。"
            )

            VStack(alignment: .leading, spacing: 0) {
                saveSyncOptionRow(
                    choice: .syncFolder,
                    title: "使用同步文件夹",
                    subtitle: "在“文件”中进入或新建子文件夹后点“打开”",
                    details: "• 卸载或重新签名应用后仍保留存档\n• 通过 iCloud 云盘在多台设备间同步\n• 覆盖本机存档前自动备份，冲突时保留两份"
                ) {
                    if let folder = flow.syncFolderName {
                        HStack(spacing: 10) {
                            Image(systemName: "folder.fill")
                                .font(.subheadline)
                                .foregroundColor(HubTheme.primary)
                            Text(localized("同步文件夹：%@", folder))
                                .font(.footnote.weight(.medium))
                                .foregroundColor(HubTheme.text)
                                .lineLimit(1)
                            Spacer(minLength: 8)
                            Button("更换") {
                                pickerAdvancesOnSuccess = false
                                showingSyncPicker = true
                            }
                            .font(.footnote.weight(.semibold))
                            .foregroundColor(HubTheme.primary)
                            .disabled(flow.isSyncing)
                        }
                        .padding(.horizontal, 12)
                        .padding(.vertical, 9)
                        .background(HubTheme.variant)
                        .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
                        .padding(.top, 8)
                    }
                }

                Divider()
                    .padding(.vertical, 6)

                saveSyncOptionRow(
                    choice: .skip,
                    title: "我想跳过（仅保存在本机）",
                    subtitle: "无需设置同步文件夹",
                    details: "• 存档仅保存在本机“文件”的 AliceHub 文件夹中\n• 卸载或更换签名重装应用会删除本地存档\n• 之后随时可在设置中开启存档同步"
                ) {
                    EmptyView()
                }
            }
            .padding(16)
            .background(HubTheme.surface)
            .clipShape(RoundedRectangle(cornerRadius: 22, style: .continuous))

            if flow.isSyncing {
                HStack(spacing: 12) {
                    ProgressView()
                    Text("正在同步本地存档…")
                        .font(.subheadline)
                        .foregroundColor(HubTheme.secondary)
                }
                .padding(.top, 14)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    private func saveSyncOptionRow<Extra: View>(
        choice: OnboardingSaveSyncChoice,
        title: String,
        subtitle: String,
        details: String,
        @ViewBuilder extra: () -> Extra
    ) -> some View {
        let selected = flow.saveSyncChoice == choice
        return VStack(alignment: .leading, spacing: 0) {
            Button {
                withAnimation(reduceMotion ? nil : .easeInOut(duration: 0.25)) {
                    flow.saveSyncChoice = choice
                }
            } label: {
                HStack(alignment: .top, spacing: 12) {
                    Image(systemName: selected ? "checkmark.circle.fill" : "circle")
                        .font(.title3)
                        .foregroundColor(selected ? HubTheme.primary : HubTheme.secondary.opacity(0.6))
                        .padding(.top, 2)
                        .accessibilityHidden(true)

                    VStack(alignment: .leading, spacing: 3) {
                        Text(LocalizedStringKey(title))
                            .font(.body.weight(.semibold))
                            .foregroundColor(HubTheme.text)
                            .fixedSize(horizontal: false, vertical: true)
                        Text(LocalizedStringKey(subtitle))
                            .font(.footnote)
                            .foregroundColor(HubTheme.secondary)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                    Spacer(minLength: 0)
                }
                .padding(.vertical, 8)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .disabled(flow.isSyncing)
            .accessibilityAddTraits(selected ? [.isSelected] : [])

            if selected {
                VStack(alignment: .leading, spacing: 4) {
                    Text(LocalizedStringKey(details))
                        .font(.subheadline)
                        .foregroundColor(HubTheme.secondary)
                        .lineSpacing(3)
                        .fixedSize(horizontal: false, vertical: true)
                    extra()
                }
                .padding(.leading, 34)
                .padding(.trailing, 4)
                .padding(.bottom, 10)
                .transition(reduceMotion ? .identity : .opacity)
            }
        }
    }

    private var onlineInstallPage: some View {
        VStack(alignment: .leading, spacing: 0) {
            OnboardingPageIcon(symbol: "icloud.and.arrow.down")
                .padding(.bottom, 14)

            OnboardingHeading(
                title: "在线安装",
                subtitle: "直接在 AliceHub 中下载游戏与更新，之后可在设置中开启或关闭。"
            )

            Toggle(isOn: Binding(
                get: { flow.onlineInstallEnabled },
                set: { flow.requestOnlineInstall($0) }
            )) {
                Text("在线安装")
                    .font(.body.weight(.semibold))
                    .foregroundColor(HubTheme.text)
            }
            .padding(.horizontal, 18)
            .padding(.vertical, 14)
            .frame(minHeight: 60)
            .background(HubTheme.surface)
            .clipShape(RoundedRectangle(cornerRadius: 22, style: .continuous))
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    private var bottomBar: some View {
        HStack {
            Button("上一步") {
                navigatingBackward = true
                withAnimation(reduceMotion ? nil : .easeOut(duration: 0.22)) {
                    _ = flow.goBack()
                }
            }
            .font(.body.weight(.semibold))
            .foregroundColor(HubTheme.primary)
            .frame(minHeight: 44)
            .padding(.horizontal, 8)
            .opacity(flow.step.canGoBack ? 1 : 0)
            .disabled(!flow.canGoBack)
            .accessibilityHidden(!flow.step.canGoBack)

            Spacer()

            Button {
                handlePrimaryTap()
            } label: {
                Text(LocalizedStringKey(flow.primaryButtonTitleKey))
                    .font(.headline)
                    .foregroundColor(HubTheme.onPrimary)
                    .padding(.horizontal, 22)
                    .frame(minWidth: 118, minHeight: 48)
                    .background(HubTheme.primary.opacity(flow.isSyncing ? 0.55 : 1))
                    .clipShape(RoundedRectangle(cornerRadius: 16, style: .continuous))
            }
            .buttonStyle(.plain)
            .disabled(flow.isSyncing)
        }
    }

    private func handlePrimaryTap() {
        navigatingBackward = false
        var nextState = flow
        let action = nextState.handlePrimaryAction()
        switch action {
        case .none:
            return
        case .advance:
            withAnimation(reduceMotion ? nil : .easeOut(duration: 0.22)) {
                flow = nextState
            }
        case .pickSyncFolder:
            pickerAdvancesOnSuccess = true
            showingSyncPicker = true
        case .clearSyncAndAdvance:
            flow.beginSync()
            SaveSyncFolder.enqueue {
                SaveSyncFolder.clear()
                DispatchQueue.main.async {
                    navigatingBackward = false
                    withAnimation(reduceMotion ? nil : .easeOut(duration: 0.22)) {
                        flow.completeClearSync()
                    }
                }
            }
        case .finish(let onlineEnabled):
            onComplete(onlineEnabled)
        }
    }

    private func configureSyncFolder(_ folder: URL, advanceOnSuccess: Bool) {
        let activeLanguage = localized.language
        let capturedBookmark: Data
        do {
            capturedBookmark = try SaveSyncFolder.captureBookmark(for: folder)
        } catch {
            advanceAfterSyncAlert = false
            syncAlertMessage = error.localizedDescription
            return
        }
        flow.beginSync()
        SaveSyncFolder.enqueue {
            let errorMessage: String?
            let summary: SaveSync.Summary?
            do {
                summary = try SaveSyncFolder.replaceAndSyncAll(withBookmark: capturedBookmark)
                errorMessage = nil
            } catch {
                summary = nil
                errorMessage = error.localizedDescription
            }
            let name = SaveSyncFolder.displayName ?? (errorMessage == nil ? folder.lastPathComponent : nil)
            let warning = errorMessage == nil
                ? summary.flatMap {
                    OnboardingSyncNotice.warning(
                        pushed: $0.pushed,
                        conflicts: $0.conflicts,
                        skipped: $0.skipped,
                        language: activeLanguage
                    )
                }
                : nil
            DispatchQueue.main.async {
                if let errorMessage {
                    flow.failSync(folderName: name)
                    advanceAfterSyncAlert = false
                    syncAlertMessage = errorMessage
                } else if let warning {
                    flow.completeSync(folderName: name, advance: false)
                    advanceAfterSyncAlert = advanceOnSuccess
                    syncAlertMessage = warning
                } else {
                    navigatingBackward = false
                    advanceAfterSyncAlert = false
                    withAnimation(reduceMotion ? nil : .easeOut(duration: 0.22)) {
                        flow.completeSync(folderName: name, advance: advanceOnSuccess)
                    }
                }
            }
        }
    }

    private func dismissSyncAlert() {
        let shouldAdvance = advanceAfterSyncAlert
        advanceAfterSyncAlert = false
        syncAlertMessage = nil
        if shouldAdvance {
            navigatingBackward = false
            withAnimation(reduceMotion ? nil : .easeOut(duration: 0.22)) {
                flow.advanceAfterSyncNotice()
            }
        }
    }

    private func restartWelcomeAnimation() {
        welcomeStartDate = Date()
        welcomeFinished = reduceMotion
        welcomeRunToken &+= 1
    }
}

private struct OnboardingPageIcon: View {
    let symbol: String

    var body: some View {
        Image(systemName: symbol)
            .font(.system(size: 22, weight: .semibold))
            .foregroundColor(HubTheme.primary)
            .frame(width: 48, height: 48)
            .background(HubTheme.primary.opacity(0.14))
            .clipShape(RoundedRectangle(cornerRadius: 16, style: .continuous))
            .accessibilityHidden(true)
    }
}

private struct OnboardingHeading: View {
    let title: String
    let subtitle: String

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(LocalizedStringKey(title))
                .font(.title.weight(.semibold))
                .foregroundColor(HubTheme.text)
                .accessibilityAddTraits(.isHeader)
            Text(LocalizedStringKey(subtitle))
                .font(.body)
                .foregroundColor(HubTheme.secondary)
                .fixedSize(horizontal: false, vertical: true)
        }
        .padding(.bottom, 22)
    }
}

private struct OnboardingWelcomeAssets {
    struct Tile {
        let spec: OnboardingWelcomeTimeline.TileSpec
        let image: Image
    }

    let width: CGFloat
    let height: CGFloat
    let fullImage: Image
    let tiles: [Tile]

    static let shared: OnboardingWelcomeAssets? = load()

    private static func load() -> OnboardingWelcomeAssets? {
        guard let url = Bundle.main.url(forResource: "ic_launcher", withExtension: "png"),
              let uiImage = UIImage(contentsOfFile: url.path),
              let cgImage = uiImage.cgImage else { return nil }
        let specs = OnboardingWelcomeTimeline.generateTiles(from: cgImage)
        let tiles: [Tile] = specs.compactMap { spec in
            guard let cropped = cgImage.cropping(to: spec.rect) else { return nil }
            return Tile(spec: spec, image: Image(decorative: cropped, scale: 1).interpolation(.none))
        }
        return OnboardingWelcomeAssets(
            width: CGFloat(cgImage.width),
            height: CGFloat(cgImage.height),
            fullImage: Image(decorative: cgImage, scale: 1).interpolation(.none),
            tiles: tiles
        )
    }
}

private struct OnboardingWelcomeIcon: View {
    let playTime: Double

    var body: some View {
        Group {
            if let assets = OnboardingWelcomeAssets.shared {
                Canvas { context, size in
                    let centerX = size.width / 2
                    let centerY = size.height / 2
                    let iconSize = min(size.width, size.height) * CGFloat(OnboardingWelcomeTimeline.iconBoxRatio)
                    let left = centerX - iconSize / 2
                    let top = centerY - iconSize / 2

                    if playTime < OnboardingWelcomeTimeline.tileSettleStartMs {
                        let scaleX = iconSize / assets.width
                        let scaleY = iconSize / assets.height
                        for tile in assets.tiles {
                            guard let motion = OnboardingWelcomeTimeline.tileMotion(
                                for: tile.spec,
                                at: playTime,
                                iconSize: Double(iconSize)
                            ) else { continue }
                            let dest = CGRect(
                                x: left + CGFloat(tile.spec.x) * scaleX + CGFloat(motion.dx),
                                y: top + CGFloat(tile.spec.y) * scaleY + CGFloat(motion.dy),
                                width: CGFloat(tile.spec.width) * scaleX,
                                height: CGFloat(tile.spec.height) * scaleY
                            )
                            var tileContext = context
                            tileContext.opacity = motion.opacity
                            tileContext.draw(tile.image, in: dest)
                        }
                    } else {
                        let scale = CGFloat(OnboardingWelcomeTimeline.settleScale(at: playTime))
                        let scaledSize = iconSize * scale
                        let dest = CGRect(
                            x: centerX - scaledSize / 2,
                            y: centerY - scaledSize / 2,
                            width: scaledSize,
                            height: scaledSize
                        )
                        context.draw(assets.fullImage, in: dest)
                    }

                    let peak = OnboardingWelcomeTimeline.glintPeak(at: playTime)
                    if peak > 0 {
                        let pixel = iconSize / 38.0
                        let cx = centerX + 0.48 * iconSize
                        let cy = centerY - 0.46 * iconSize
                        let arm = pixel * CGFloat(1.0 + 2.0 * peak)
                        let outer = Color(white: 0.27).opacity((220.0 / 255.0) * peak)
                        let inner = Color.white.opacity(peak)
                        context.fill(
                            Path(CGRect(x: cx - arm, y: cy - pixel, width: arm * 2, height: pixel * 2)),
                            with: .color(outer)
                        )
                        context.fill(
                            Path(CGRect(x: cx - pixel, y: cy - arm, width: pixel * 2, height: arm * 2)),
                            with: .color(outer)
                        )
                        context.fill(
                            Path(CGRect(x: cx - pixel / 2, y: cy - arm, width: pixel, height: arm * 2)),
                            with: .color(inner)
                        )
                        context.fill(
                            Path(CGRect(x: cx - arm, y: cy - pixel / 2, width: arm * 2, height: pixel)),
                            with: .color(inner)
                        )
                    }
                }
            } else {
                Image(systemName: "gamecontroller.fill")
                    .font(.system(size: 56))
                    .foregroundColor(HubTheme.primary)
            }
        }
        .frame(width: 170, height: 170)
        .accessibilityHidden(true)
    }
}
