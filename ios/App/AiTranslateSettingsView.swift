import SwiftUI

struct AiTranslateSettingsView: View {
    var onConfigChanged: (() -> Void)? = nil
    @HubLocalizedText private var localized
    @State private var config: AiTranslateConfig = AiTranslateConfig.load()
    @State private var testing = false
    @State private var testResult: String? = nil
    @State private var testIsError = false

    private func persist(_ next: AiTranslateConfig) {
        let norm = next.normalized()
        config = norm
        norm.save()
        onConfigChanged?()
    }

    private func selectPreset(_ preset: AiTranslateProviderPreset) {
        var next = config
        next.providerId = preset.id
        next.apiUrl = preset.endpoint
        next.model = preset.defaultModel
        persist(next)
    }

    private func runConnectionTest() {
        guard !testing else { return }
        testing = true
        testResult = nil
        testIsError = false
        let current = config.normalized()
        Task { @MainActor in
            do {
                let sample = "\u{304A}\u{306F}\u{3088}\u{3046}\u{3054}\u{3056}\u{3044}\u{307E}\u{3059}\u{3002}"
                let out = try await AiTranslateClient.shared.translate(sample, config: current)
                testResult = out.isEmpty ? localized("连接成功，但返回为空") : out
                testIsError = out.isEmpty
            } catch {
                testResult = error.localizedDescription
                testIsError = true
            }
            testing = false
        }
    }

    var body: some View {
        List {
            Section {
                Toggle("启用 AI 实时翻译", isOn: Binding(
                    get: { config.enabled },
                    set: { var n = config; n.enabled = $0; persist(n) }
                ))
                Picker("翻译模式", selection: Binding(
                    get: { config.mode },
                    set: { var n = config; n.mode = $0; persist(n) }
                )) {
                    Text("悬浮字幕").tag("subtitles")
                    Text("注入替换").tag("inject")
                }
                if !config.isInjectMode {
                    Toggle("透明字幕背景", isOn: Binding(
                        get: { config.transparentSubtitles },
                        set: { var n = config; n.transparentSubtitles = $0; persist(n) }
                    ))
                }
            } header: {
                Text("AI 实时翻译")
            } footer: {
                Text("支持 System 4、System 3.5 与 System 1–3 引擎文本捕获；注入替换模式可在下次文本输出时直接替换对话框内容。")
            }.listRowBackground(HubTheme.surface)

            Section("服务商与模型") {
                Picker("服务商预设", selection: Binding(
                    get: { config.providerId },
                    set: { newId in
                        if let preset = AiTranslateProviderPreset.find(id: newId) {
                            selectPreset(preset)
                        }
                    }
                )) {
                    ForEach(AiTranslateProviderPreset.all) { preset in
                        Text(verbatim: preset.label).tag(preset.id)
                    }
                }
                TextField("API 地址", text: Binding(
                    get: { config.apiUrl },
                    set: { var n = config; n.apiUrl = $0; persist(n) }
                ))
                .textInputAutocapitalization(.never)
                .disableAutocorrection(true)
                SecureField("API 密钥", text: Binding(
                    get: { config.apiKey },
                    set: { var n = config; n.apiKey = $0; persist(n) }
                ))
                TextField("模型名称", text: Binding(
                    get: { config.model },
                    set: { var n = config; n.model = $0; persist(n) }
                ))
                .textInputAutocapitalization(.never)
                .disableAutocorrection(true)
                Picker("目标语言", selection: Binding(
                    get: { config.targetLanguage },
                    set: { var n = config; n.targetLanguage = $0; persist(n) }
                )) {
                    Text("简体中文").tag("zh-CN")
                    Text("繁體中文").tag("zh-TW")
                    Text("English").tag("en")
                    Text("한국어").tag("ko")
                }
                VStack(alignment: .leading, spacing: 6) {
                    HStack {
                        Text("采样温度")
                        Spacer()
                        Text(String(format: "%.2f", config.temperature))
                            .foregroundColor(.secondary)
                            .monospacedDigit()
                    }
                    Slider(
                        value: Binding(
                            get: { config.temperature },
                            set: { var n = config; n.temperature = $0; persist(n) }
                        ),
                        in: 0.0...1.0,
                        step: 0.05
                    )
                }
            }.listRowBackground(HubTheme.surface)

            Section("自定义提示词") {
                TextField("留空使用默认视觉小说翻译提示词", text: Binding(
                    get: { config.systemPrompt },
                    set: { var n = config; n.systemPrompt = $0; persist(n) }
                ))
            }.listRowBackground(HubTheme.surface)

            Section("连接测试与缓存") {
                Button {
                    runConnectionTest()
                } label: {
                    HStack {
                        Label("测试翻译连接", systemImage: "network")
                        if testing {
                            Spacer()
                            ProgressView().controlSize(.small)
                        }
                    }
                }
                .disabled(testing)
                if let testResult {
                    Text(verbatim: testResult)
                        .font(.footnote)
                        .foregroundColor(testIsError ? .red : .secondary)
                }
                Button(role: .destructive) {
                    AiTranslateClient.shared.clearCache()
                    testResult = localized("已清空翻译缓存")
                    testIsError = false
                } label: {
                    Label("清空翻译缓存", systemImage: "trash")
                }
            }.listRowBackground(HubTheme.surface)
        }
        .listStyle(.insetGrouped)
        .modifier(HubListStyle())
        .navigationTitle(localized("AI 实时翻译"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
