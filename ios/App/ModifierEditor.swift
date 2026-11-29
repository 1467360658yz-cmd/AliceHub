import SwiftUI

extension ModifierCheat {
    func label(in language: HubLanguage) -> String {
        language.text(title, arguments: amount.map { [$0] } ?? [])
    }
}

struct ModifierEditor: View {
    private struct PendingAction {
        let title: String
        let message: String
        let perform: () -> Void
    }

    @Environment(\.dismiss) private var dismiss
    @HubLocalizedText private var localized
    let title: String
    let fields: [ModifierField]
    let summary: [String]
    @State private var initial: [String: String]
    let quickAction: ModifierCheat?
    let confirmOnApply: Bool
    let confirmQuickAction: Bool
    let apply: ([String: Any]) -> Void
    @State private var input: [String: String]
    @State private var pendingAction: PendingAction?

    init(_ title: String, fields: [ModifierField], state: [String: Any], summary: [String] = [],
         quickAction: ModifierCheat? = nil, confirmOnApply: Bool = false, confirmQuickAction: Bool = true,
         apply: @escaping ([String: Any]) -> Void) {
        self.title = title
        self.fields = fields
        self.summary = summary
        self.quickAction = quickAction
        self.confirmOnApply = confirmOnApply
        self.confirmQuickAction = confirmQuickAction
        self.apply = apply
        let values = Dictionary(uniqueKeysWithValues: fields.map { ($0.id, $0.initialValue(in: state)) })
        _initial = State(initialValue: values)
        _input = State(initialValue: values)
    }

    var body: some View {
        let changes = ModifierField.changes(from: input, excluding: initial)
        let hasInvalid = input.values.contains {
            let value = $0.trimmingCharacters(in: .whitespacesAndNewlines)
            return !value.isEmpty && Int32(value) == nil
        }
        Form {
            if !summary.isEmpty {
                Section {
                    ForEach(summary, id: \.self) { Text($0) }
                }
            }
            Section {
                ForEach(fields) { field in
                    HStack {
                        Text(localized(field.title))
                        Spacer()
                        TextField("不修改", text: Binding(
                            get: { input[field.id, default: ""] },
                            set: { input[field.id] = $0 }
                        ))
                        .keyboardType(.numbersAndPunctuation)
                        .multilineTextAlignment(.trailing)
                        .monospacedDigit()
                        .accessibilityLabel(localized(field.title))
                    }
                }
            }
            if let quickAction {
                Section {
                    Button(quickAction.label(in: localized.language)) {
                        if confirmQuickAction || quickAction.highRisk {
                            let actionLabel = quickAction.label(in: localized.language)
                            pendingAction = PendingAction(
                                title: localized("确认高危修改"),
                                message: localized("即将对「%@」执行「%@」。此操作会大幅修改当前游戏数值，生效后难以还原，建议先手动保存或备份存档。确定继续吗？", title, actionLabel)
                            ) {
                                apply(quickAction.action)
                                dismiss()
                            }
                        } else {
                            apply(quickAction.action)
                            dismiss()
                        }
                    }
                }
            }
        }
        .modifier(HubListStyle())
        .navigationTitle(title)
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            ToolbarItem(placement: .confirmationAction) {
                Button("应用") {
                    if confirmOnApply {
                        pendingAction = PendingAction(
                            title: localized("确认批量修改"),
                            message: localized("即将对「%@」批量应用 %lld 项修改，生效后难以还原，建议先手动保存或备份存档。确定继续吗？", title, changes.count)
                        ) {
                            apply(changes)
                            dismiss()
                        }
                    } else {
                        apply(changes)
                        dismiss()
                    }
                }.disabled(changes.isEmpty || hasInvalid)
            }
        }
        .alert(
            pendingAction?.title ?? "",
            isPresented: Binding(get: { pendingAction != nil }, set: { if !$0 { pendingAction = nil } }),
            presenting: pendingAction
        ) { item in
            Button("确认执行", role: .destructive) { item.perform() }
            Button("取消", role: .cancel) {}
        } message: { item in
            Text(item.message)
        }
    }
}
