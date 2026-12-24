import SwiftUI
import UIKit
import UniformTypeIdentifiers

private struct ModSelection: Identifiable { let id: Int }
private struct ModImport: Identifiable { let folder: Bool; var id: Bool { folder } }

struct ModManagerView: View {
    @ObservedObject var library: GameLibrary
    @StateObject private var model: ModManagerModel
    @AppStorage(OnlineInstall.storageKey) private var onlineInstall = false
    @State private var localOptions = false
    @State private var switching = false
    @State private var confirmRestore = false
    @State private var selected: ModSelection?
    @State private var importing: ModImport?
    @State private var cleanLocal = false
    @State private var localMode = false
    @Environment(\.dismiss) private var dismiss
    @HubLocalizedText private var localized

    init(game: Game, descriptor: ModGameDescriptor, library: GameLibrary) {
        self.library = library
        _model = StateObject(wrappedValue: ModManagerModel(directory: game.url, descriptor: descriptor))
    }

    private var showOnlineSection: Bool {
        onlineInstall && model.descriptor.supportsOnlineMod
    }

    private var switchableGames: [Game] {
        library.games.filter { ModGameDescriptor.resolve(for: $0) == model.descriptor }
    }

    var body: some View {
        NavigationView {
            modList
            .listStyle(.insetGrouped).modifier(HubListStyle())
            .disabled(model.busy)
            .navigationTitle(localized(model.descriptor.isCnPatch ? "安装汉化补丁" : "MOD 管理"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("完成") { dismiss() }.disabled(model.busy) }
                ToolbarItem(placement: .primaryAction) {
                    if showOnlineSection {
                        Button { Task { await model.loadCatalog() } } label: { Image(systemName: "arrow.clockwise") }
                            .accessibilityLabel("重新获取").disabled(model.busy || model.loading)
                    }
                }
            }
            .overlay { if model.busy { ModInstallProgress(installer: model.installer) } }
        }
        .navigationViewStyle(.stack)
        .modifier(HubAppearanceModifier())
        .interactiveDismissDisabled(model.busy)
        .task { if showOnlineSection { await model.loadCatalog() }; library.refreshAsync() }
        .onChange(of: model.busy) { busy in if !busy { library.refreshAsync() } }
        .onDisappear { library.refreshAsync() }
        .confirmationDialog(localized(model.descriptor.isCnPatch ? "本地安装汉化补丁" : "本地安装 MOD"), isPresented: $localOptions, titleVisibility: .visible) {
            Button("从压缩包安装") { DispatchQueue.main.async { importing = ModImport(folder: false) } }
            Button("从文件夹安装") { DispatchQueue.main.async { importing = ModImport(folder: true) } }
            Button("取消", role: .cancel) {}
        } message: {
            Text(localized(cleanLocal ? "完整安装将先还原原版，再安装所选文件。" : "增量安装保留现有 MOD 文件，请先安装对应基础版本。"))
        }
        .confirmationDialog("选择本地安装方式", isPresented: $localMode, titleVisibility: .visible) {
            Button("完整安装（替换现有 MOD）") { cleanLocal = true; DispatchQueue.main.async { localOptions = true } }
            Button("增量补丁（保留基础版本）") { cleanLocal = false; DispatchQueue.main.async { localOptions = true } }
            Button("取消", role: .cancel) {}
        }
        .confirmationDialog("切换目录", isPresented: $switching, titleVisibility: .visible) {
            ForEach(switchableGames) { game in
                Button(directorySwitchLabel(for: game)) { model.select(game.url); library.refreshAsync() }
            }
            Button("取消", role: .cancel) {}
        }
        .alert(localized(model.descriptor.isCnPatch ? "卸载汉化补丁" : "卸载 MOD"), isPresented: $confirmRestore) {
            Button("取消", role: .cancel) {}
            Button("确定", role: .destructive) { model.restore() }
        } message: { Text(localized(model.descriptor.isCnPatch ? "确定卸载汉化补丁并还原原版吗？存档会保留。" : "确定卸载 MOD 并还原原版吗？存档会保留。")) }
        .alert("操作失败", isPresented: Binding(get: { model.error != nil }, set: { if !$0 { model.error = nil } })) {
            Button("好", role: .cancel) { model.error = nil }
        } message: { Text(model.error ?? "") }
        .sheet(item: $selected) { selection in ModReleaseDetail(model: model, index: selection.id) }
        .sheet(item: $importing) { selection in
            ModDocumentPicker(folder: selection.folder) { source in
                importing = nil
                if let source { model.installLocal(source, folder: selection.folder, cleanReplace: cleanLocal) }
            }
        }
    }

    private var modList: some View {
        List {
            headerSection
            if let notice = model.notice {
                Section { Label(notice, systemImage: "checkmark.circle").foregroundColor(HubTheme.success) }
            }
            if model.isRance10UidSupported {
                rance10UidSection
            }
            if showOnlineSection {
                onlineReleasesSection
            }
        }
    }

    @ViewBuilder
    private var headerSection: some View {
        Section {
            HubSectionHeader(title: model.directory.lastPathComponent, subtitle: model.status(in: localized.language), symbol: "shippingbox")
            if switchableGames.count > 1 || model.descriptor.supportsOnlineMod {
                Button { switching = true } label: {
                    HubActionLabel(title: "切换目录", symbol: "folder")
                }.buttonStyle(.plain)
            }
            if showOnlineSection {
                Button {
                    if let plan = model.plan { model.install(plan.steps) }
                    else { Task { await model.loadCatalog() } }
                } label: {
                    Label(model.updateTitle(in: localized.language), systemImage: "arrow.down.circle")
                        .lineLimit(1)
                        .minimumScaleFactor(0.8)
                        .frame(maxWidth: .infinity)
                }.buttonStyle(HubPrimaryButton()).disabled(model.updateDisabled)
            }
            Button { localMode = true } label: {
                HubActionLabel(title: model.descriptor.isCnPatch ? "本地安装汉化补丁" : "本地安装 MOD", symbol: "archivebox")
            }.buttonStyle(.plain)
            Button(localized(model.descriptor.isCnPatch ? "卸载汉化补丁" : "卸载 MOD"), role: .destructive) { confirmRestore = true }
                .disabled(!model.canRestore)
            if model.switchBlockedByNoBackup {
                Text("当前整合包无原版备份，无法原地切换其他 MOD 系列，请先安装原版游戏后再安装。")
                    .font(.footnote)
                    .foregroundColor(HubTheme.warning)
            }
        }.listRowBackground(HubTheme.surface)
    }

    @ViewBuilder
    private var onlineReleasesSection: some View {
        Section("在线版本") {
            if model.availableGroups.count > 1 {
                Picker("MOD 系列", selection: Binding(
                    get: { model.selectedGroup },
                    set: { model.selectGroup($0) }
                )) {
                    ForEach(model.availableGroups, id: \.self) { group in
                        Text(group).tag(group)
                    }
                }
                .pickerStyle(.segmented)
            }
            if model.visibleReleases.isEmpty {
                if model.loading { ProgressView("正在加载…") }
                else { Text(localized(model.loadFailed ? "获取失败，请检查网络" : (model.descriptor.isCnPatch ? "暂无可用汉化补丁" : "暂无可用版本"))).foregroundColor(.secondary) }
            }
            ForEach(Array(model.visibleReleases.enumerated()), id: \.offset) { index, entry in
                Button { selected = ModSelection(id: index) } label: {
                    ModReleaseRow(entry: entry, latest: index == 0, installed: model.installedIndex == index, base: isBase(entry, index))
                }.buttonStyle(.plain)
            }
        }.listRowBackground(HubTheme.surface)
    }

    @ViewBuilder
    private var rance10UidSection: some View {
        Section {
            NavigationLink {
                Rance10UidManagerView(model: model)
            } label: {
                VStack(alignment: .leading, spacing: 3) {
                    HubActionLabel(title: "MOD UID 管理", symbol: "key")
                    Text(uidSummaryText)
                        .font(.system(.footnote, design: .monospaced))
                        .foregroundColor(model.uidState.isLaunchConfigConflict ? HubTheme.warning : .secondary)
                        .lineLimit(1)
                }
                .padding(.vertical, 2)
            }
        }.listRowBackground(HubTheme.surface)
    }

    private var uidSummaryText: String {
        if model.uidState.isLaunchConfigConflict {
            return localized("UID：AsraTest.ini 为启动配置（CodeName=），已保护禁止写入")
        }
        if let uid = model.uidState.uid {
            return localized("UID：%@", uid)
        }
        if model.uidState.isMalformedUidFile {
            return localized("UID：AsraTest.ini 内容格式异常")
        }
        return localized("UID：未生成（首次启动日不落 MOD 时自动创建）")
    }

    private func directorySwitchLabel(for game: Game) -> String {
        let label = game.name.isEmpty ? game.displayName : game.name
        guard let info = InstalledModInfo.readOrInfer(game.url) else {
            return label + " · " + localized("原版")
        }
        if !model.descriptor.isCnPatch, !info.group.isEmpty, info.group.caseInsensitiveCompare(info.version) != .orderedSame {
            return label + " · " + info.group + " · " + info.version
        }
        return label + " · " + info.version
    }

    private func isBase(_ entry: ModReleaseEntry, _ index: Int) -> Bool {
        guard model.hasMod, model.installedIndex != index, !entry.isPatch, let info = model.installed,
              !ModCatalog.groupsConflict(entry.group, info.group) else { return false }
        return (info.baseFileId > 0 && info.baseFileId == entry.fileId) || info.baseVersion.map { !$0.isEmpty && ModCatalog.normalizeModVersionKey($0) == ModCatalog.normalizeModVersionKey(entry.version) } == true
    }
}

private struct Rance10UidManagerView: View {
    @ObservedObject var model: ModManagerModel
    @State private var editingUid = false
    @State private var uidInput = ""
    @State private var confirmGenerateUid = false
    @State private var confirmClearUid = false
    @HubLocalizedText private var localized

    var body: some View {
        uidList
            .listStyle(.insetGrouped).modifier(HubListStyle())
            .disabled(model.busy)
            .navigationTitle("MOD UID 管理")
            .navigationBarTitleDisplayMode(.inline)
            .alert("随机生成新 UID", isPresented: $confirmGenerateUid) {
                Button("取消", role: .cancel) {}
                Button("确定", role: .destructive) { model.generateUid() }
            } message: {
                Text(localized("确定用新的随机 12 位 UID 覆盖当前 UID（%@）吗？本地绑定缓存也会一并清除。", model.uidState.uid ?? ""))
            }
            .alert("清除 UID", isPresented: $confirmClearUid) {
                Button("取消", role: .cancel) {}
                Button("确定", role: .destructive) { model.clearUid() }
            } message: {
                Text("确定删除当前目录下的 AsraTest.ini 与 AsraBound.ini 吗？下次启动 MOD 将自动生成新 UID。")
            }
            .sheet(isPresented: $editingUid) {
                Rance10UidEditSheet(uidInput: $uidInput) { raw in
                    if model.saveUid(raw) {
                        editingUid = false
                    }
                }
            }
    }

    private var uidList: some View {
        List {
            if let notice = model.notice {
                Section { Label(notice, systemImage: "checkmark.circle").foregroundColor(HubTheme.success) }
            }
            statusSection
            actionsSection
        }
    }

    @ViewBuilder
    private var statusSection: some View {
        Section {
            HubSectionHeader(title: model.directory.lastPathComponent, subtitle: uidBindStatusText, symbol: "key")
            Text(uidValueText)
                .font(.system(.subheadline, design: .monospaced))
                .foregroundColor(model.uidState.isLaunchConfigConflict ? HubTheme.warning : .primary)
                .textSelection(.enabled)
                .padding(.vertical, 2)
        }.listRowBackground(HubTheme.surface)
    }

    @ViewBuilder
    private var actionsSection: some View {
        Section {
            Button {
                if let uid = model.uidState.uid {
                    copyToClipboard(uid)
                    model.markUidCopied(uid)
                }
            } label: {
                HubActionLabel(title: "复制 UID", symbol: "doc.on.doc")
            }.buttonStyle(.plain).disabled(model.uidState.uid == nil)
            Button {
                uidInput = model.uidState.uid ?? ""
                editingUid = true
            } label: {
                HubActionLabel(title: "编辑 / 导入 UID", symbol: "pencil")
            }.buttonStyle(.plain).disabled(model.uidState.isLaunchConfigConflict)
            Button {
                if model.uidState.uid != nil {
                    confirmGenerateUid = true
                } else {
                    model.generateUid()
                }
            } label: {
                HubActionLabel(title: "随机生成新 UID", symbol: "die.face.5")
            }.buttonStyle(.plain).disabled(model.uidState.isLaunchConfigConflict)
            Button {
                model.resetUidBindCache()
            } label: {
                HubActionLabel(title: "重置本地绑定缓存", symbol: "arrow.counterclockwise")
            }.buttonStyle(.plain).disabled(!model.uidState.hasBoundFile)
            Button(localized("清除 UID"), role: .destructive) {
                confirmClearUid = true
            }
            .disabled(model.uidState.isLaunchConfigConflict || (!model.uidState.hasUidFile && !model.uidState.hasBoundFile))
        }.listRowBackground(HubTheme.surface)
    }

    private var uidValueText: String {
        if model.uidState.isLaunchConfigConflict {
            return localized("UID：AsraTest.ini 为启动配置（CodeName=），已保护禁止写入")
        }
        if let uid = model.uidState.uid {
            return localized("UID：%@", uid)
        }
        if model.uidState.isMalformedUidFile {
            return localized("UID：AsraTest.ini 内容格式异常")
        }
        return localized("UID：未生成（首次启动日不落 MOD 时自动创建）")
    }

    private var uidBindStatusText: String {
        if model.uidState.isBoundLocally, let bound = model.uidState.boundUid {
            return localized("本地绑定缓存：已绑定（%@）", bound)
        }
        if let bound = model.uidState.boundUid {
            return localized("本地绑定缓存：UID 不一致（%@）", bound)
        }
        return localized("本地绑定缓存：未缓存 · 保存在 AsraTest.ini")
    }

    private func copyToClipboard(_ text: String) {
        #if canImport(AppKit)
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(text, forType: .string)
        #elseif canImport(UIKit)
        UIPasteboard.general.string = text
        #endif
    }
}

private struct Rance10UidEditSheet: View {
    @Binding var uidInput: String
    let onSave: (String) -> Void
    @Environment(\.dismiss) private var dismiss
    @State private var validationError: String?

    var body: some View {
        NavigationView {
            Form {
                Section {
                    TextField("输入 1–32 位纯数字（或粘贴 DKuid:…）", text: $uidInput)
                        .font(.system(.body, design: .monospaced))
                        .textInputAutocapitalization(.never)
                        .disableAutocorrection(true)
                } footer: {
                    VStack(alignment: .leading, spacing: 6) {
                        if let validationError {
                            Text(validationError)
                                .foregroundColor(.red)
                        }
                        Text("修改 UID 后会自动清除本地绑定缓存（AsraBound.ini），下次进入游戏将重新校验绑定状态。")
                    }
                }
            }
            .navigationTitle("编辑 / 导入 MOD UID")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("取消") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("保存") {
                        guard let normalized = Rance10UidManager.normalizeUidInput(uidInput) else {
                            validationError = hubText("UID 格式无效：请输入 1–32 位纯数字（或 DKuid:数字）")
                            return
                        }
                        validationError = nil
                        onSave(normalized)
                    }
                }
            }
        }
        .navigationViewStyle(.stack)
        #if os(macOS)
        .frame(minWidth: 420, minHeight: 220)
        #endif
    }
}

private struct ModInstallProgress: View {
    @ObservedObject var installer: ModInstaller
    var body: some View {
        ZStack {
            Color.black.opacity(0.3).ignoresSafeArea()
            VStack(spacing: 20) {
                Text(installer.progressText).font(.subheadline).multilineTextAlignment(.center)
                if let fraction = installer.fraction { ProgressView(value: fraction) }
                else { ProgressView() }
                Button("取消", role: .cancel) { installer.cancel() }
            }.padding(24).frame(maxWidth: 320).background(.regularMaterial).cornerRadius(16).padding()
        }
    }
}

private struct ModDocumentPicker: UIViewControllerRepresentable {
    let folder: Bool
    let selected: (URL?) -> Void
    func makeCoordinator() -> Coordinator { Coordinator(selected: selected) }
    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let types = ["zip", "rar", "7z", "tar", "gz", "xz", "tgz", "txz", "iso"].compactMap { UTType(filenameExtension: $0) }
        let picker = UIDocumentPickerViewController(forOpeningContentTypes: folder ? [.folder] : types)
        picker.delegate = context.coordinator
        return picker
    }
    func updateUIViewController(_ controller: UIDocumentPickerViewController, context: Context) {}
    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        let selected: (URL?) -> Void
        init(selected: @escaping (URL?) -> Void) { self.selected = selected }
        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) { selected(urls.first) }
        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) { selected(nil) }
    }
}
