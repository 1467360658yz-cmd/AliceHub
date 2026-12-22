import Foundation
import Combine

struct AiTranslateProviderPreset: Identifiable, Equatable, Sendable {
    let id: String
    let label: String
    let endpoint: String
    let defaultModel: String
    let requiresApiKey: Bool
    let isAnthropic: Bool

    static let all: [AiTranslateProviderPreset] = [
        .init(id: "deepseek", label: "DeepSeek", endpoint: "https://api.deepseek.com/v1", defaultModel: "deepseek-chat", requiresApiKey: true, isAnthropic: false),
        .init(id: "gemini", label: "Gemini", endpoint: "https://generativelanguage.googleapis.com/v1beta/openai", defaultModel: "gemini-2.5-flash", requiresApiKey: true, isAnthropic: false),
        .init(id: "openai", label: "OpenAI", endpoint: "https://api.openai.com/v1", defaultModel: "gpt-4o-mini", requiresApiKey: true, isAnthropic: false),
        .init(id: "claude", label: "Claude", endpoint: "https://api.anthropic.com/v1", defaultModel: "claude-3-5-haiku-latest", requiresApiKey: true, isAnthropic: true),
        .init(id: "qwen", label: "Qwen", endpoint: "https://dashscope.aliyuncs.com/compatible-mode/v1", defaultModel: "qwen-turbo", requiresApiKey: true, isAnthropic: false),
        .init(id: "zhipu", label: "Zhipu GLM", endpoint: "https://open.bigmodel.cn/api/paas/v4", defaultModel: "glm-4-flash", requiresApiKey: true, isAnthropic: false),
        .init(id: "kimi", label: "Kimi", endpoint: "https://api.moonshot.cn/v1", defaultModel: "moonshot-v1-8k", requiresApiKey: true, isAnthropic: false),
        .init(id: "doubao", label: "Volcengine Ark", endpoint: "https://ark.cn-beijing.volces.com/api/v3", defaultModel: "doubao-1-5-lite-32k", requiresApiKey: true, isAnthropic: false),
        .init(id: "minimax", label: "MiniMax", endpoint: "https://api.minimaxi.com/v1", defaultModel: "MiniMax-Text-01", requiresApiKey: true, isAnthropic: false),
        .init(id: "siliconflow", label: "SiliconFlow", endpoint: "https://api.siliconflow.cn/v1", defaultModel: "Qwen/Qwen2.5-7B-Instruct", requiresApiKey: true, isAnthropic: false),
        .init(id: "openrouter", label: "OpenRouter", endpoint: "https://openrouter.ai/api/v1", defaultModel: "google/gemini-2.5-flash", requiresApiKey: true, isAnthropic: false),
        .init(id: "groq", label: "Groq", endpoint: "https://api.groq.com/openai/v1", defaultModel: "llama-3.3-70b-versatile", requiresApiKey: true, isAnthropic: false),
        .init(id: "xai", label: "xAI Grok", endpoint: "https://api.x.ai/v1", defaultModel: "grok-2-latest", requiresApiKey: true, isAnthropic: false),
        .init(id: "sakura", label: "SakuraLLM", endpoint: "http://127.0.0.1:8080/v1", defaultModel: "sakura", requiresApiKey: false, isAnthropic: false),
        .init(id: "ollama", label: "Ollama", endpoint: "http://127.0.0.1:11434/v1", defaultModel: "qwen2.5:7b", requiresApiKey: false, isAnthropic: false),
    ]

    static func find(id: String) -> AiTranslateProviderPreset? {
        all.first { $0.id == id }
    }
}

struct AiTranslateConfig: Codable, Equatable, Sendable {
    static let storageKey = "hub.aiTranslate.config.v1"

    var enabled: Bool = false
    var providerId: String = "deepseek"
    var apiUrl: String = "https://api.deepseek.com/v1"
    var apiKey: String = ""
    var model: String = "deepseek-chat"
    var targetLanguage: String = "zh-CN"
    var mode: String = "subtitles"
    var temperature: Double = 0.2
    var transparentSubtitles: Bool = false
    var systemPrompt: String = ""

    var isInjectMode: Bool { mode == "inject" }
    var isAnthropicEndpoint: Bool {
        providerId == "claude" || apiUrl.lowercased().contains("anthropic.com")
    }

    func normalized() -> AiTranslateConfig {
        var copy = self
        copy.apiUrl = copy.apiUrl.trimmingCharacters(in: .whitespacesAndNewlines)
        copy.apiKey = copy.apiKey.trimmingCharacters(in: .whitespacesAndNewlines)
        copy.model = copy.model.trimmingCharacters(in: .whitespacesAndNewlines)
        copy.temperature = min(max(copy.temperature.isFinite ? copy.temperature : 0.2, 0.0), 1.0)
        if copy.mode != "inject" && copy.mode != "subtitles" {
            copy.mode = "subtitles"
        }
        if copy.targetLanguage.isEmpty {
            copy.targetLanguage = "zh-CN"
        }
        return copy
    }

    static func load(defaults: UserDefaults = .standard) -> AiTranslateConfig {
        guard let data = defaults.data(forKey: storageKey),
              let decoded = try? JSONDecoder().decode(AiTranslateConfig.self, from: data) else {
            return AiTranslateConfig()
        }
        return decoded.normalized()
    }

    func save(defaults: UserDefaults = .standard) {
        let norm = normalized()
        if let data = try? JSONEncoder().encode(norm) {
            defaults.set(data, forKey: Self.storageKey)
        }
        NotificationCenter.default.post(name: .aliceHubAiTranslateConfigChanged, object: nil)
    }

    var resolvedEndpointURL: URL? {
        var base = apiUrl.trimmingCharacters(in: .whitespacesAndNewlines)
        while base.hasSuffix("/") { base.removeLast() }
        guard !base.isEmpty else { return nil }
        if isAnthropicEndpoint {
            if base.hasSuffix("/messages") { return URL(string: base) }
            if base.hasSuffix("/v1") { return URL(string: base + "/messages") }
            return URL(string: base + "/v1/messages")
        }
        if base.hasSuffix("/chat/completions") { return URL(string: base) }
        return URL(string: base + "/chat/completions")
    }

    var effectiveSystemPrompt: String {
        let custom = systemPrompt.trimmingCharacters(in: .whitespacesAndNewlines)
        if !custom.isEmpty { return custom }
        return "You are a visual novel translator. Translate the following Japanese game dialogue into natural \(targetLanguage). Output ONLY the translation without explanations, notes, or quotes."
    }
}

extension Notification.Name {
    static let aliceHubAiTranslateConfigChanged = Notification.Name("AliceHubAiTranslateConfigChanged")
    static let aliceHubAiSubtitleUpdated = Notification.Name("AliceHubAiSubtitleUpdated")
}

final class AiTranslateClient: @unchecked Sendable {
    static let shared = AiTranslateClient()

    private let cacheLock = NSLock()
    private var cache: [String: String] = [:]
    private var cacheOrder: [String] = []
    private let maxCacheEntries = 2048
    private let session: URLSession

    init(session: URLSession? = nil) {
        if let session {
            self.session = session
        } else {
            let cfg = URLSessionConfiguration.default
            cfg.timeoutIntervalForRequest = 20
            cfg.timeoutIntervalForResource = 30
            self.session = URLSession(configuration: cfg)
        }
    }

    static func stripThinkTags(_ raw: String) -> String {
        var text = raw
        while let open = text.range(of: "<think>", options: .caseInsensitive),
              let close = text.range(of: "</think>", options: .caseInsensitive, range: open.upperBound..<text.endIndex) {
            text.removeSubrange(open.lowerBound..<close.upperBound)
        }
        return text.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    func clearCache() {
        cacheLock.lock()
        cache.removeAll()
        cacheOrder.removeAll()
        cacheLock.unlock()
    }

    func cachedTranslation(for source: String, config: AiTranslateConfig) -> String? {
        let key = cacheKey(source: source, config: config)
        cacheLock.lock()
        defer { cacheLock.unlock() }
        return cache[key]
    }

    private func cacheKey(source: String, config: AiTranslateConfig) -> String {
        "\(config.targetLanguage)|\(config.model)|\(source)"
    }

    private func storeCache(_ translated: String, for source: String, config: AiTranslateConfig) {
        let key = cacheKey(source: source, config: config)
        cacheLock.lock()
        defer { cacheLock.unlock() }
        if cache[key] == nil {
            cacheOrder.append(key)
            if cacheOrder.count > maxCacheEntries {
                let oldest = cacheOrder.removeFirst()
                cache.removeValue(forKey: oldest)
            }
        }
        cache[key] = translated
    }

    func translate(_ rawText: String, config: AiTranslateConfig? = nil) async throws -> String {
        let cfg = (config ?? AiTranslateConfig.load()).normalized()
        let text = rawText.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !text.isEmpty else { return "" }
        if let hit = cachedTranslation(for: text, config: cfg) {
            return hit
        }
        guard let url = cfg.resolvedEndpointURL else {
            throw URLError(.badURL)
        }
        var req = URLRequest(url: url)
        req.httpMethod = "POST"
        req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        if cfg.isAnthropicEndpoint {
            if !cfg.apiKey.isEmpty {
                req.setValue(cfg.apiKey, forHTTPHeaderField: "x-api-key")
            }
            req.setValue("2023-06-01", forHTTPHeaderField: "anthropic-version")
            let body: [String: Any] = [
                "model": cfg.model,
                "max_tokens": 512,
                "temperature": cfg.temperature,
                "system": cfg.effectiveSystemPrompt,
                "messages": [
                    ["role": "user", "content": text],
                ],
            ]
            req.httpBody = try JSONSerialization.data(withJSONObject: body)
        } else {
            if !cfg.apiKey.isEmpty {
                req.setValue("Bearer \(cfg.apiKey)", forHTTPHeaderField: "Authorization")
            }
            let body: [String: Any] = [
                "model": cfg.model,
                "temperature": cfg.temperature,
                "max_tokens": 512,
                "messages": [
                    ["role": "system", "content": cfg.effectiveSystemPrompt],
                    ["role": "user", "content": text],
                ],
            ]
            req.httpBody = try JSONSerialization.data(withJSONObject: body)
        }

        let (data, response) = try await session.data(for: req)
        if let http = response as? HTTPURLResponse, !(200...299).contains(http.statusCode) {
            let detail = String(data: data, encoding: .utf8)?.prefix(200) ?? ""
            throw NSError(domain: "AiTranslate", code: http.statusCode,
                          userInfo: [NSLocalizedDescriptionKey: "HTTP \(http.statusCode) \(detail)"])
        }
        guard let json = try JSONSerialization.jsonObject(with: data) as? [String: Any] else {
            throw CocoaError(.coderReadCorrupt)
        }
        var extracted = ""
        if cfg.isAnthropicEndpoint {
            if let blocks = json["content"] as? [[String: Any]] {
                extracted = blocks.compactMap { $0["text"] as? String }.joined()
            }
        } else if let choices = json["choices"] as? [[String: Any]],
                  let msg = choices.first?["message"] as? [String: Any],
                  let content = msg["content"] as? String {
            extracted = content
        }
        let cleaned = Self.stripThinkTags(extracted)
        if !cleaned.isEmpty {
            storeCache(cleaned, for: text, config: cfg)
        }
        return cleaned
    }
}

final class AiTranslateSessionBridge: @unchecked Sendable {
    static let shared = AiTranslateSessionBridge()

    private let stateLock = NSLock()
    private var activeEngineKind: String?
    private var inFlightSources: Set<String> = []
    private var lastSubtitleText: String = ""

    var currentSubtitle: String {
        stateLock.lock()
        defer { stateLock.unlock() }
        return lastSubtitleText
    }

    func publishSubtitle(_ translated: String, original: String = "") {
        stateLock.lock()
        lastSubtitleText = translated
        stateLock.unlock()
        DispatchQueue.main.async {
            NotificationCenter.default.post(
                name: .aliceHubAiSubtitleUpdated,
                object: nil,
                userInfo: ["translated": translated, "original": original]
            )
        }
    }

    func clearSubtitle() {
        publishSubtitle("", original: "")
    }

    func setActiveEngine(_ engineKind: String?) {
        stateLock.lock()
        activeEngineKind = engineKind
        inFlightSources.removeAll()
        if engineKind == nil {
            lastSubtitleText = ""
        }
        stateLock.unlock()
        if engineKind == nil {
            clearSubtitle()
        }
    }

    func handleCapturedSource(_ source: String, submit: @escaping (String, String) -> Void) {
        let trimmed = source.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        let cfg = AiTranslateConfig.load()
        guard cfg.enabled else { return }
        if let hit = AiTranslateClient.shared.cachedTranslation(for: trimmed, config: cfg) {
            if cfg.isInjectMode {
                submit(source, hit)
            } else {
                publishSubtitle(hit, original: trimmed)
            }
            return
        }
        stateLock.lock()
        let inserted = inFlightSources.insert(trimmed).inserted
        stateLock.unlock()
        guard inserted else { return }
        Task.detached(priority: .userInitiated) { [weak self] in
            defer {
                self?.stateLock.lock()
                self?.inFlightSources.remove(trimmed)
                self?.stateLock.unlock()
            }
            do {
                let translated = try await AiTranslateClient.shared.translate(trimmed, config: cfg)
                guard !translated.isEmpty else { return }
                if cfg.isInjectMode {
                    submit(source, translated)
                } else {
                    self?.publishSubtitle(translated, original: trimmed)
                }
            } catch {
                // Keep gameplay uninterrupted on transient API errors.
            }
        }
    }
}
