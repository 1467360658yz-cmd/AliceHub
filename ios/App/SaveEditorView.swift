import SwiftUI

struct SaveEditorView: View {
    let game: Game
    let directory: URL
    @Environment(\.dismiss) private var dismiss

    /// The native save summary/writer only understand Rance X progress saves (`LocalSaveN.asd`).
    nonisolated static func isProgressSave(_ url: URL) -> Bool {
        url.lastPathComponent.range(of: #"^LocalSave\d+\.asd$"#, options: [.regularExpression, .caseInsensitive]) != nil
    }

    nonisolated static func supports(_ gameDirectory: URL) -> Bool {
        let names = (try? FileManager.default.contentsOfDirectory(atPath: gameDirectory.path)) ?? []
        return names.contains { name in
            name.caseInsensitiveCompare("Rance10.ain") == .orderedSame || name.contains("ランス10") || name.contains("兰斯10")
        }
    }

    private var saves: [URL] {
        let keys: [URLResourceKey] = [.isRegularFileKey]
        guard let walker = FileManager.default.enumerator(at: directory, includingPropertiesForKeys: keys) else { return [] }
        return walker.compactMap { $0 as? URL }
            .filter { (try? $0.resourceValues(forKeys: Set(keys)).isRegularFile) == true }
            .filter { Self.isProgressSave($0) }
            .sorted { $0.path < $1.path }
    }

    var body: some View {
        NavigationView {
            List {
                Section {
                    HubSectionHeader(title: game.displayName, symbol: "slider.horizontal.3")
                }.listRowBackground(HubTheme.surface)
                Section {
                    NavigationLink {
                        GlobalSaveEditorView(editor: GlobalSaveEditor(directory: directory))
                    } label: {
                        Label("全局存档", systemImage: "globe")
                    }
                }.listRowBackground(HubTheme.surface)
                let files = saves
                if files.isEmpty {
                    HubSectionHeader(title: "暂无可编辑存档", symbol: "doc.text")
                }
                ForEach(files, id: \.self) { url in
                    NavigationLink(url.relativeFilePath(to: directory) ?? url.lastPathComponent) {
                        SaveFileEditor(url: url)
                    }
                }
            }
            .listStyle(.insetGrouped).modifier(HubListStyle())
            .navigationTitle("修改存档")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button("关闭") { dismiss() } } }
        }
        .navigationViewStyle(.stack)
        .modifier(HubAppearanceModifier())
    }
}

struct SaveFileEditor: View {
    static let highRiskBatchKeys: Set<String> = ModifierBridge.highRiskLocalSaveKeys

    static func hasHighRiskChanges(_ changes: [String: Any]) -> Bool {
        ModifierBridge.hasHighRiskLocalSaveChanges(changes)
    }

    let url: URL
    @HubLocalizedText private var localized
    @State private var original: [String: Int] = [:]
    @State private var values: [String: String] = [:]
    @State private var keys: [String] = []
    @State private var error: String?
    @State private var message: String?
    @State private var pendingSave: [String: Int]?

    var body: some View {
        Form {
            if let error {
                Text(error).foregroundColor(.red)
            } else {
                Section {
                    ForEach(keys, id: \.self) { key in
                        HStack {
                            Text(key)
                            Spacer()
                            TextField("", text: Binding(get: { values[key] ?? "" }, set: { values[key] = $0 }))
                                .keyboardType(.numbersAndPunctuation).multilineTextAlignment(.trailing).frame(maxWidth: 140)
                        }
                    }
                }
                if let message { Text(message).foregroundColor(.secondary) }
            }
        }
        .modifier(HubListStyle())
        .navigationTitle(url.lastPathComponent)
        .toolbar { ToolbarItem(placement: .confirmationAction) { Button("保存", action: save).disabled(error != nil) } }
        .onAppear(perform: load)
        .alert(
            localized("确认保存高危修改"),
            isPresented: Binding(get: { pendingSave != nil }, set: { if !$0 { pendingSave = nil } }),
            presenting: pendingSave
        ) { changes in
            Button("确认保存", role: .destructive) { commitSave(changes) }
            Button("取消", role: .cancel) {}
        } message: { changes in
            Text(highRiskSummary(for: changes))
        }
    }

    private func highRiskSummary(for changes: [String: Int]) -> String {
        let fields = changes.keys.filter { Self.highRiskBatchKeys.contains($0) }.sorted().joined(separator: ", ")
        return localized("本次保存包含全卡牌或全角色批量修改字段（%@），将直接改写 %@。写入前会自动备份为 .mod.bak，确定继续保存吗？", fields, url.lastPathComponent)
    }

    private func load() {
        let summary = ModifierBridge.readLocalSave(url)
        guard summary["valid"] as? Bool == true else {
            error = hubText("无法读取存档：%@", summary["error"] as? String ?? hubText("未知错误"))
            return
        }
        let fields = ModifierBridge.editableFields(summary)
        original = Dictionary(uniqueKeysWithValues: fields.map { ($0.key, $0.value) })
        values = original.mapValues(String.init)
        keys = fields.map(\.key)
        error = nil
    }

    private func save() {
        var changes: [String: Int] = [:]
        for key in keys {
            guard let text = values[key], let value = Int(text.trimmingCharacters(in: .whitespaces)) else {
                message = hubText("%@ 不是有效整数", key)
                return
            }
            if value != original[key] { changes[key] = value }
        }
        guard !changes.isEmpty else { message = hubText("没有修改"); return }
        if Self.hasHighRiskChanges(changes) {
            pendingSave = changes
        } else {
            commitSave(changes)
        }
    }

    private func commitSave(_ changes: [String: Int]) {
        do {
            try ModifierBridge.writeLocalSave(url, changes: changes)
            load()
            let rejected = changes.filter { original[$0.key] != $0.value }.map(\.key).sorted()
            message = rejected.isEmpty
                ? hubText("已保存 %lld 项", changes.count)
                : hubText("以下字段未能写入：%@", rejected.joined(separator: ", "))
        } catch {
            message = hubText("保存失败")
        }
    }
}
