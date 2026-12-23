// Adapted from ios/App/ModReleaseDetail.swift by macos/Scripts/port-pages.py
import SwiftUI

struct ModReleaseDetail: View {
    @ObservedObject var model: ModManagerModel
    let index: Int
    @Environment(\.dismiss) private var dismiss
    @HubLocalizedText private var localized
    @ObservedObject private var queue = DownloadQueue.shared

    var body: some View {
        NavigationStack {
            let releases = model.visibleReleases
            if releases.indices.contains(index) {
                let entry = releases[index]
                let switchingGroup = model.hasMod && ModCatalog.groupsConflict(entry.group, model.installed?.group)
                let switchBlocked = switchingGroup && !model.canRestore
                let detailActions = ModManagerPolicy.actions(releases, index: index, hasMod: model.hasMod, installed: model.installed, canRestore: model.canRestore)
                List {
                    Section {
                        HubSectionHeader(title: entry.version, subtitle: entry.isPatch ? "增量补丁" : "完整版本", symbol: "shippingbox")
                    }.listRowBackground(HubTheme.surface)
                    Section {
                        if !entry.group.isEmpty { Text(localized("系列：%@", entry.group)) }
                        Text(localized("文件：%@", entry.fileName)).textSelection(.enabled)
                        if entry.expectedSize > 0 { Text(localized("大小：%@", ModCatalog.formatSize(entry.expectedSize))) }
                        if !entry.formattedDate.isEmpty { Text(localized("时间：%@", entry.formattedDate)) }
                        Text(entry.isPatch ? localized("增量补丁 · 需 %@", entry.baseVersion ?? "-") : localized(model.descriptor.isCnPatch ? "完整汉化补丁" : "完整版本"))
                    }
                    if switchBlocked {
                        Section {
                            Text("当前整合包无原版备份，无法原地切换其他 MOD 系列，请先安装原版游戏后再安装。")
                                .foregroundColor(HubTheme.warning)
                        }
                    } else if entry.isPatch, let base = entry.baseVersion,
                       !ModCatalog.hasMatchingBaseForPatch(releases, patchIdx: index, hasMod: model.hasMod, installed: model.installed) {
                        Section { Text(localized("未安装 %@，建议组合安装", base)).foregroundColor(HubTheme.warning) }
                    }
                    if !entry.changelog.isEmpty { Section("更新说明") { Text(entry.changelog).textSelection(.enabled) } }
                    if !detailActions.isEmpty {
                        Section {
                            ForEach(Array(detailActions.enumerated()), id: \.offset) { _, action in
                                Button(localized(action.title)) { dismiss(); model.install(action.steps) }
                            }
                        }.disabled(model.busy || queue.contains(DownloadQueue.modKey(model.directory)))
                    }
                }
                .listStyle(.inset).modifier(HubListStyle())
                .navigationTitle(entry.version)
                .toolbar { ToolbarItem(placement: .cancellationAction) { Button("取消") { dismiss() } } }
            }
        }.modifier(HubAppearanceModifier())
    }
}

struct ModReleaseRow: View {
    let entry: ModReleaseEntry
    let latest: Bool
    let installed: Bool
    let base: Bool
    @HubLocalizedText private var localized
    @ObservedObject private var queue = DownloadQueue.shared
    @Environment(\.colorScheme) private var colorScheme

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(entry.version).font(.headline).foregroundColor(.primary)
            HStack {
                if latest { chip(localized("最新"), HubTheme.primaryChip, HubTheme.primaryChipBackground) }
                if installed { chip(localized("已装"), HubTheme.success, HubTheme.successBackground) }
                else if base { chip(localized("基础"), HubTheme.success, HubTheme.successBackground) }
                if entry.isPatch { chip(localized("补丁"), HubTheme.neutral, HubTheme.neutralBackground) }
            }
            Text(ModManagerPolicy.meta(entry, language: localized.language)).font(.caption).foregroundColor(HubTheme.secondary).fixedSize(horizontal: false, vertical: true)
        }.padding(.vertical, 5)
    }
    private func chip(_ title: String, _ fg: Color, _ bg: Color) -> some View {
        Text(title).font(.caption.weight(.medium)).padding(.horizontal, 7).padding(.vertical, 3)
            .foregroundColor(fg).background(bg).clipShape(Capsule())
            .overlay(
                Capsule()
                    .strokeBorder(fg.opacity(colorScheme == .dark ? 0.26 : 0.16), lineWidth: 0.75)
            )
    }
}
