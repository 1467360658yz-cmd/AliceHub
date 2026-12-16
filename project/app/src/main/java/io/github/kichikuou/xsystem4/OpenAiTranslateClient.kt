package io.github.kichikuou.xsystem4

import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedReader
import java.io.IOException
import java.io.InputStreamReader
import java.net.HttpURLConnection
import java.net.SocketTimeoutException
import java.net.URI
import java.net.URL
import java.util.Collections
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicReference

/**
 * Lightweight OpenAI-compatible Chat Completions client built on [HttpURLConnection].
 *
 * Works with DeepSeek, OpenAI, SiliconFlow, OpenRouter, local Ollama, and any custom
 * OpenAI-compatible proxy without adding third-party HTTP dependencies.
 */
object OpenAiTranslateClient {
    private const val MAX_RESPONSE_BYTES = 512 * 1024
    private const val MAX_SSE_BYTES = 2 * 1024 * 1024
    private const val STREAM_PARTIAL_THROTTLE_NS = 40_000_000L

    internal enum class MaxTokensMode {
        MAX_TOKENS,
        MAX_COMPLETION_TOKENS,
        OMIT
    }

    private val thinkingHintUnsupported = Collections.synchronizedSet(HashSet<String>())
    private val maxTokensModeByEndpoint = ConcurrentHashMap<String, MaxTokensMode>()
    private val streamingUnsupported = Collections.synchronizedSet(HashSet<String>())

    // Pre-compiled regexes so hot-path cache checks and batch parsing avoid per-call compilation.
    private val BRACKET_TAG_REGEX = Regex(
        "(?m)^[ \\t]*(?:[-*•][ \\t]*)?(?:\\*\\*)?(?:\\[|【|［)(\\d+)(?:\\]|】|］)(?:\\*\\*)?[ \\t]*[:：]?[ \\t]*"
    )
    private val INLINE_BRACKET_REGEX = Regex(
        "(?:^|\\s)(?:\\*\\*)?(?:\\[|【|［)(\\d+)(?:\\]|】|］)(?:\\*\\*)?[ \\t]*[:：]?[ \\t]*"
    )
    private val PAREN_TAG_REGEX = Regex(
        "(?m)^[ \\t]*(?:[-*•][ \\t]*)?(?:\\*\\*)?(?:\\(|（)(\\d+)(?:\\)|）)(?:\\*\\*)?[ \\t]*[:：]?[ \\t]*"
    )
    private val NUMBERED_LIST_REGEX = Regex(
        "(?m)^[ \\t]*(?:[-*•][ \\t]*)?(?:\\*\\*)?(\\d+)(?:\\.|、|\\)|）|:|：)(?:\\*\\*)?[ \\t]*"
    )
    private val SOURCE_SPLIT_REGEX = Regex(
        "[\\s「」『』“”‘’\"'（）()【】\\[\\]。．.！!？?、，,：:；;…・～~—―‐\\-–]+"
    )
    private val COMMA_CLAUSE_REGEX = Regex("[^，,、。！？!?\\n]+[，,、]+")
    private val SENTENCE_SEGMENT_REGEX = Regex(
        "(?:「[^」]+」|『[^』]+』|[^。！？!?\\n]+[。！？!?]+(?:[」』”’”）)])?)"
    )
    private val THINK_BLOCK_REGEX = Regex("(?is)<(?:think|thought)>.*?</(?:think|thought)>")
    private val UNCLOSED_THINK_OPEN_REGEX = Regex("(?is)<(?:think|thought)>")

    internal fun resetCompatibilityCachesForTest() {
        thinkingHintUnsupported.clear()
        maxTokensModeByEndpoint.clear()
        streamingUnsupported.clear()
    }

    internal fun computeSingleMaxTokens(sourceText: String): Int {
        val estimated = sourceText.length.toLong() * 4L + 192L
        return estimated.coerceIn(256L, 2048L).toInt()
    }

    internal fun computeBatchMaxTokens(items: List<String>): Int {
        val totalSourceChars = items.sumOf { it.length.toLong() }
        val estimated = totalSourceChars * 4L + items.size.toLong() * 64L + 256L
        return estimated.coerceIn(512L, 4096L).toInt()
    }

    private fun endpointCompatKey(apiBaseUrl: String, model: String): String {
        val authority = try {
            val uri = URI(apiBaseUrl.trim())
            (uri.rawAuthority ?: uri.host)?.lowercase(Locale.ROOT).orEmpty()
        } catch (_: Throwable) {
            ""
        }
        val m = model.trim().lowercase(Locale.ROOT)
        return if (authority.isNotEmpty() && m.isNotEmpty()) "$authority|$m" else ""
    }

    init {
        try {
            if (System.getProperty("http.maxConnections").isNullOrBlank()) {
                System.setProperty("http.maxConnections", "8")
            }
        } catch (_: Throwable) {
        }
    }

    data class TranslateResult @JvmOverloads constructor(
        val translatedText: String,
        val latencyMs: Long,
        val verifiedStateless: Boolean = false,
        val verificationFailed: Boolean = false
    )

    class TranslateException(
        val httpCode: Int,
        message: String,
        cause: Throwable? = null
    ) : IOException(message, cause)

    class CancelHandle {
        private val activeConn = AtomicReference<HttpURLConnection?>(null)
        @Volatile
        var cancelled: Boolean = false
            private set

        internal fun attach(conn: HttpURLConnection) {
            activeConn.set(conn)
            if (cancelled) {
                try {
                    conn.disconnect()
                } catch (_: Throwable) {
                }
            }
        }

        internal fun detach(conn: HttpURLConnection) {
            activeConn.compareAndSet(conn, null)
        }

        fun cancel() {
            cancelled = true
            activeConn.getAndSet(null)?.let { conn ->
                try {
                    conn.disconnect()
                } catch (_: Throwable) {
                }
            }
        }
    }

    /**
     * Normalizes a user-provided OpenAI-compatible base URL into the full
     * `/chat/completions` endpoint URL.
     */
    fun resolveCompletionsEndpoint(rawBaseUrl: String): String {
        val trimmed = rawBaseUrl.trim()
        if (trimmed.isEmpty()) {
            throw TranslateException(0, "API Base URL 不能为空")
        }
        val uri = try {
            URI(trimmed)
        } catch (e: Throwable) {
            throw TranslateException(0, "API Base URL 格式无效", e)
        }
        val scheme = uri.scheme?.lowercase(Locale.ROOT)
        if (scheme != "http" && scheme != "https") {
            throw TranslateException(0, "API Base URL 必须以 http:// 或 https:// 开头")
        }
        val host = uri.host?.lowercase(Locale.ROOT).orEmpty()
        if (host.isBlank()) {
            throw TranslateException(0, "API Base URL 缺少主机名")
        }
        if (scheme == "http" && !AiTranslateConfig.isLocalOrLanHost(host)) {
            throw TranslateException(0, "非本机/局域网地址请使用 https:// 协议")
        }
        val authority = uri.rawAuthority
            ?: throw TranslateException(0, "API Base URL 缺少主机名")
        val path = uri.rawPath.orEmpty().trimEnd('/')
        val resolvedPath = when {
            path.lowercase(Locale.ROOT).endsWith("/chat/completions") -> path
            host == "generativelanguage.googleapis.com" && path.isEmpty() ->
                "/v1beta/openai/chat/completions"
            host == "generativelanguage.googleapis.com" &&
                (path.equals("/v1beta", ignoreCase = true) || path.equals("/v1", ignoreCase = true)) ->
                "$path/openai/chat/completions"
            path.isEmpty() -> "/v1/chat/completions"
            else -> "$path/chat/completions"
        }
        val querySuffix = uri.rawQuery?.takeIf { it.isNotEmpty() }?.let { "?$it" }.orEmpty()
        return "$scheme://$authority$resolvedPath$querySuffix"
    }

    @JvmOverloads
    fun buildSystemPrompt(
        targetLanguage: String,
        sourceLanguage: String,
        glossary: String,
        customPrompt: String,
        compact: Boolean = false
    ): String {
        val sb = StringBuilder()
        if (compact) {
            if (sourceLanguage.isNotBlank() && sourceLanguage != AiTranslateConfig.SOURCE_AUTO) {
                sb.append("Translate ONLY the current game text from ").append(sourceLanguage)
                    .append(" to ").append(targetLanguage).append(". ")
            } else {
                sb.append("Translate ONLY the current game text to ").append(targetLanguage).append(". ")
            }
            sb.append("Output ONLY one natural translation of the current input without notes, quotes, or markdown. Never repeat previous lines or output duplicate sentences. Merge mid-sentence line breaks naturally.")
        } else {
            sb.append("You are an accurate, natural visual novel and RPG dialogue translator.\n")
            if (sourceLanguage.isNotBlank() && sourceLanguage != AiTranslateConfig.SOURCE_AUTO) {
                sb.append("Translate the user's game dialogue from ").append(sourceLanguage)
                    .append(" into ").append(targetLanguage).append(".\n")
            } else {
                sb.append("Translate the user's game dialogue into ").append(targetLanguage).append(".\n")
            }
            sb.append("Rules:\n")
            sb.append("- Output ONLY the translated text for the latest user message. Never add notes, explanations, quotes, or markdown.\n")
            sb.append("- Never repeat previous dialogue and never output the same sentence twice.\n")
            sb.append("- Keep speaker names, dialogue brackets, tone, line breaks, and numeric/symbol tokens faithful.\n")
            sb.append("- If the input is already in ").append(targetLanguage)
                .append(", return it unchanged.\n")
        }

        val glossaryEntries = AiTranslateConfig.parseGlossaryEntries(glossary)
        if (glossaryEntries.isNotEmpty()) {
            sb.append("\nGlossary:\n")
            for ((src, dst) in glossaryEntries) {
                sb.append("- ").append(src).append(" => ").append(dst).append('\n')
            }
        }
        if (customPrompt.isNotBlank()) {
            sb.append("\nExtra:\n").append(customPrompt.trim()).append('\n')
        }
        return sb.toString().trim()
    }

    // Retry only against text the model actually saw, including the compact prompt's limits.
    private fun requestHistory(
        config: AiTranslateConfig.EffectiveConfig,
        history: List<Pair<String, String>>,
        compact: Boolean
    ): List<Pair<String, String>> {
        if (config.contextTurns <= 0) return emptyList()
        if (!compact) {
            return history.takeLast(config.contextTurns).filter { (src, dst) -> src.isNotBlank() && dst.isNotBlank() }
        }
        val (src, dst) = history.lastOrNull() ?: return emptyList()
        if (src.isBlank() || dst.isBlank() || isIncompleteTrailingClause(src) || isIncompleteTrailingClause(dst)) {
            return emptyList()
        }
        fun reference(line: String) = line.replace('\n', ' ').trim().take(200)
        return listOf(reference(src) to reference(dst))
    }

    @JvmOverloads
    fun buildRequestBody(
        config: AiTranslateConfig.EffectiveConfig,
        sourceText: String,
        recentHistory: List<Pair<String, String>>,
        compact: Boolean = false
    ): JSONObject = buildBodyWithHistory(config, sourceText, requestHistory(config, recentHistory, compact), compact)

    private fun buildBodyWithHistory(
        config: AiTranslateConfig.EffectiveConfig,
        sourceText: String,
        historySlice: List<Pair<String, String>>,
        compact: Boolean,
        stream: Boolean = false
    ): JSONObject {
        val messages = JSONArray()
        // Keep the system prompt 100% static/byte-identical across the session so providers
        // (DeepSeek, OpenAI, Gemini, Claude, Qwen) achieve maximum KV prefix cache hits.
        val systemContent = buildSystemPrompt(
            targetLanguage = config.targetLanguage,
            sourceLanguage = config.sourceLanguage,
            glossary = config.glossary,
            customPrompt = config.customPrompt,
            compact = compact
        )
        messages.put(JSONObject().put("role", "system").put("content", systemContent))
        val userContent = if (compact) {
            // Place mutable single-line reference context inside the user message rather than
            // mutating the system prompt, while still avoiding fake assistant turns in inject mode.
            val prev = historySlice.lastOrNull()
            if (prev != null) {
                val (prevSrc, prevDst) = prev
                buildString {
                    append("Previous line (reference ONLY — do NOT translate, merge, or repeat it):\n")
                    append("Source: ").append(prevSrc).append('\n')
                    append("Translation: ").append(prevDst).append("\n\n")
                    append("Current line to translate (output ONLY its translation):\n")
                    append(sourceText)
                }
            } else {
                sourceText
            }
        } else {
            for ((src, dst) in historySlice) {
                messages.put(JSONObject().put("role", "user").put("content", src))
                messages.put(JSONObject().put("role", "assistant").put("content", dst))
            }
            sourceText
        }
        messages.put(JSONObject().put("role", "user").put("content", userContent))

        val body = JSONObject()
            .put("model", config.model)
            .put("temperature", config.temperature)
            .put("max_tokens", computeSingleMaxTokens(sourceText))
            .put("stream", stream)
            .put("messages", messages)
        return body
    }

    /**
     * Attaches a provider-specific "disable hidden thinking" parameter for known
     * reasoning-by-default models (Gemini 2.5/3 Flash, Qwen3, GLM-4.5+/5, Doubao Seed)
     * so short dialogue translations return in <1s instead of spending 5-15s on chain-of-thought.
     *
     * Returns true if a hint was attached (so [executeChatWithFallback] can retry cleanly
     * without the hint if a proxy/provider ever rejects it with HTTP 400/422).
     */
    internal fun applyFastThinkingHint(
        body: JSONObject,
        apiBaseUrl: String,
        model: String
    ): Boolean {
        val host = try {
            URI(apiBaseUrl.trim()).host?.lowercase(Locale.ROOT).orEmpty()
        } catch (_: Throwable) {
            ""
        }
        val m = model.trim().lowercase(Locale.ROOT)
        if (host.isEmpty() || m.isEmpty()) return false
        val cacheKey = "$host|$m"
        if (thinkingHintUnsupported.contains(cacheKey)) return false

        return when {
            (host == "generativelanguage.googleapis.com" || host == "openrouter.ai") &&
                (m.contains("gemini-2.5") || m.contains("gemini-3")) -> {
                body.put("reasoning_effort", "none")
                true
            }
            (host == "dashscope.aliyuncs.com" || host == "api.siliconflow.cn") && m.contains("qwen3") -> {
                body.put("enable_thinking", false)
                true
            }
            (host == "open.bigmodel.cn" && (m.startsWith("glm-4.5") || m.startsWith("glm-4.6") || m.startsWith("glm-5"))) ||
                (host == "ark.cn-beijing.volces.com" && m.contains("seed")) -> {
                body.put("thinking", JSONObject().put("type", "disabled"))
                true
            }
            else -> false
        }
    }

    private fun markThinkingHintUnsupported(apiBaseUrl: String, model: String) {
        val host = try {
            URI(apiBaseUrl.trim()).host?.lowercase(Locale.ROOT).orEmpty()
        } catch (_: Throwable) {
            ""
        }
        val m = model.trim().lowercase(Locale.ROOT)
        if (host.isNotEmpty() && m.isNotEmpty()) {
            thinkingHintUnsupported.add("$host|$m")
        }
    }

    private fun applyMaxTokensMode(body: JSONObject, mode: MaxTokensMode, originalMaxTokens: Int?) {
        body.remove("max_tokens")
        body.remove("max_completion_tokens")
        if (originalMaxTokens == null) return
        when (mode) {
            MaxTokensMode.MAX_TOKENS -> body.put("max_tokens", originalMaxTokens)
            MaxTokensMode.MAX_COMPLETION_TOKENS -> body.put("max_completion_tokens", originalMaxTokens)
            MaxTokensMode.OMIT -> Unit
        }
    }

    private fun errorMentionsMaxCompletionTokens(message: String?): Boolean =
        message?.contains("max_completion_tokens", ignoreCase = true) == true

    private fun errorMentionsMaxTokensParam(message: String?): Boolean {
        val m = message ?: return false
        return m.contains("max_tokens", ignoreCase = true) ||
            m.contains("max_completion_tokens", ignoreCase = true)
    }

    private fun <T> executeWithCompatFallback(
        config: AiTranslateConfig.EffectiveConfig,
        baseBody: JSONObject,
        cancelHandle: CancelHandle?,
        executor: (ByteArray) -> T
    ): T {
        val compatKey = endpointCompatKey(config.apiBaseUrl, config.model)
        val originalMaxTokens = if (baseBody.has("max_tokens")) {
            baseBody.optInt("max_tokens", -1).takeIf { it > 0 }
        } else {
            null
        }
        val initialMaxTokensMode = if (compatKey.isNotEmpty()) {
            maxTokensModeByEndpoint[compatKey] ?: MaxTokensMode.MAX_TOKENS
        } else {
            MaxTokensMode.MAX_TOKENS
        }
        val isStreamRequest = baseBody.optBoolean("stream", false)

        var currentMaxTokensMode = initialMaxTokensMode
        var tryThinkingHint = true
        var strippedThinkingHint = false

        while (true) {
            val attemptBody = JSONObject(baseBody.toString())
            applyMaxTokensMode(attemptBody, currentMaxTokensMode, originalMaxTokens)
            val appliedHint = if (tryThinkingHint) {
                applyFastThinkingHint(attemptBody, config.apiBaseUrl, config.model)
            } else {
                false
            }

            try {
                val result = executor(attemptBody.toString().toByteArray(Charsets.UTF_8))
                if (strippedThinkingHint) {
                    markThinkingHintUnsupported(config.apiBaseUrl, config.model)
                }
                if (compatKey.isNotEmpty() && currentMaxTokensMode != initialMaxTokensMode) {
                    maxTokensModeByEndpoint[compatKey] = currentMaxTokensMode
                }
                return result
            } catch (e: TranslateException) {
                if ((e.httpCode != 400 && e.httpCode != 422) || cancelHandle?.cancelled == true) {
                    throw e
                }
                val mentionsMaxTokens = errorMentionsMaxTokensParam(e.message)
                val prefersCompletionTokens = errorMentionsMaxCompletionTokens(e.message)

                // If a streaming request failed specifically because streaming is unsupported,
                // let the caller fall back to non-streaming immediately without stripping max_tokens.
                if (isStreamRequest && !mentionsMaxTokens &&
                    e.message?.contains("stream", ignoreCase = true) == true
                ) {
                    throw e
                }

                if (appliedHint && !mentionsMaxTokens) {
                    tryThinkingHint = false
                    strippedThinkingHint = true
                    continue
                }
                if (originalMaxTokens != null) {
                    val nextMode = when (currentMaxTokensMode) {
                        MaxTokensMode.MAX_TOKENS ->
                            if (prefersCompletionTokens) MaxTokensMode.MAX_COMPLETION_TOKENS else MaxTokensMode.OMIT
                        MaxTokensMode.MAX_COMPLETION_TOKENS -> MaxTokensMode.OMIT
                        MaxTokensMode.OMIT -> null
                    }
                    if (nextMode != null) {
                        currentMaxTokensMode = nextMode
                        continue
                    }
                }
                if (appliedHint) {
                    tryThinkingHint = false
                    strippedThinkingHint = true
                    continue
                }
                throw e
            }
        }
    }

    private fun executeChatWithFallback(
        config: AiTranslateConfig.EffectiveConfig,
        baseBody: JSONObject,
        cancelHandle: CancelHandle?
    ): Pair<String, Long> = executeWithCompatFallback(config, baseBody, cancelHandle) { payloadBytes ->
        executeChatRequest(config, payloadBytes, cancelHandle)
    }

    fun buildBatchRequestBody(
        config: AiTranslateConfig.EffectiveConfig,
        items: List<String>
    ): JSONObject {
        val sb = StringBuilder()
        if (config.sourceLanguage.isNotBlank() && config.sourceLanguage != AiTranslateConfig.SOURCE_AUTO) {
            sb.append("Translate each numbered game text item independently from ").append(config.sourceLanguage)
                .append(" into ").append(config.targetLanguage).append(".\n")
        } else {
            sb.append("Translate each numbered game text item independently into ").append(config.targetLanguage).append(".\n")
        }
        sb.append("Rules:\n")
        sb.append("- Keep strict 1-to-1 alignment: [N] must translate ONLY item [N].\n")
        sb.append("- Never merge adjacent items, never copy another item's translation, and never repeat the same sentence twice.\n")
        sb.append("- If [N-1] ends mid-sentence or with a comma, NEVER repeat [N-1]'s words at the start of [N].\n")
        sb.append("- Format each item strictly on its own line starting with ASCII [1], [2], ... (never use 【1】 or markdown). Output ONLY the tagged translations without notes.")
        val glossaryEntries = AiTranslateConfig.parseGlossaryEntries(config.glossary)
        if (glossaryEntries.isNotEmpty()) {
            sb.append("\nGlossary:\n")
            for ((src, dst) in glossaryEntries) {
                sb.append(src).append('=').append(dst).append('\n')
            }
        }
        if (config.customPrompt.isNotBlank()) {
            sb.append("\nExtra:\n").append(config.customPrompt.trim())
        }
        val userPayload = buildString {
            items.forEachIndexed { idx, text ->
                if (idx > 0) append('\n')
                append('[').append(idx + 1).append("] ").append(text.trim())
            }
        }
        val messages = JSONArray()
        messages.put(JSONObject().put("role", "system").put("content", sb.toString().trim()))
        messages.put(JSONObject().put("role", "user").put("content", userPayload))
        val body = JSONObject()
            .put("model", config.model)
            .put("temperature", config.temperature)
            .put("max_tokens", computeBatchMaxTokens(items))
            .put("stream", false)
            .put("messages", messages)
        return body
    }

    @JvmOverloads
    fun parseBatchTranslatedText(
        rawText: String,
        expectedCount: Int,
        allowPlainLineFallback: Boolean = true
    ): Map<Int, String> {
        if (expectedCount <= 0) return emptyMap()
        val cleaned = cleanModelOutput(rawText)
        if (cleaned.isEmpty()) return emptyMap()

        fun extractWithRegex(regex: Regex): Map<Int, String> {
            val matches = regex.findAll(cleaned).toList()
            if (matches.isEmpty()) return emptyMap()
            val accepted = ArrayList<Pair<Int, MatchResult>>(minOf(matches.size, expectedCount))
            var lastZeroIdx = -1
            var tailCutoff = cleaned.length
            for (m in matches) {
                val idx1 = m.groupValues[1].toIntOrNull() ?: continue
                val zeroIdx = idx1 - 1
                if (zeroIdx < 0) continue
                if (zeroIdx >= expectedCount) {
                    // Stop right before any out-of-range trailing tag (e.g. [3] when only 2 items
                    // were requested) so extra model rows never bleed into the last valid item.
                    if (accepted.isNotEmpty()) {
                        tailCutoff = m.range.first
                        break
                    }
                    continue
                }
                if (zeroIdx <= lastZeroIdx) {
                    // Model restarted the list (e.g. echoed [1]..[N] a second time) or repeated
                    // the current tag: stop slicing the last item right before the duplicate block
                    // so neither earlier items are overwritten nor the last item swallows a repeat.
                    if (zeroIdx == 0 || zeroIdx == lastZeroIdx) {
                        tailCutoff = m.range.first
                        break
                    }
                    // Ignore out-of-order stray numeric markers inside an item's body.
                    continue
                }
                accepted.add(zeroIdx to m)
                lastZeroIdx = zeroIdx
            }
            if (accepted.isEmpty()) return emptyMap()
            val out = LinkedHashMap<Int, String>(accepted.size)
            for (i in accepted.indices) {
                val (zeroIdx, match) = accepted[i]
                val contentStart = match.range.last + 1
                val contentEnd = if (i + 1 < accepted.size) accepted[i + 1].second.range.first else tailCutoff
                if (contentStart <= contentEnd) {
                    val value = cleaned.substring(contentStart, contentEnd).trim()
                    if (value.isNotEmpty()) {
                        out[zeroIdx] = value
                    }
                }
            }
            return out
        }

        // Strategy 1a: Square / lenticular bracketed tags: [1], 【1】, ［1］, **[1]**, - [1]:
        // Tested before parenthesized (1)/(１) so numbered dialogue lines inside a [1]-tagged item
        // are never misread as batch item boundaries.
        val bracketParsed = extractWithRegex(BRACKET_TAG_REGEX)
        if (bracketParsed.size >= expectedCount || (bracketParsed.isNotEmpty() && expectedCount == 1)) {
            return bracketParsed
        }

        // Strategy 1b: Inline bracketed markers on a single line: "[1] foo [2] bar" or "【1】foo 【2】bar"
        if (expectedCount > 1) {
            val inlineParsed = extractWithRegex(INLINE_BRACKET_REGEX)
            if (inlineParsed.size >= 2 && inlineParsed.containsKey(0) && inlineParsed.size > bracketParsed.size) {
                return inlineParsed
            }
        }
        if (bracketParsed.isNotEmpty()) {
            return bracketParsed
        }

        // Strategy 1c: Parenthesized tags: (1), （1）
        val parenParsed = extractWithRegex(PAREN_TAG_REGEX)
        if (parenParsed.isNotEmpty()) {
            return parenParsed
        }

        // Strategy 2: Standard numbered list: "1. ", "1、", "1) ", "1: ", "1： "
        val numberedParsed = extractWithRegex(NUMBERED_LIST_REGEX)
        if (numberedParsed.isNotEmpty()) {
            return numberedParsed
        }

        // Strategy 3: JSON array or JSON object {"1": "...", "2": "..."}
        if (cleaned.startsWith("[")) {
            try {
                val arr = JSONArray(cleaned)
                if (arr.length() > 0) {
                    val out = LinkedHashMap<Int, String>()
                    val limit = minOf(arr.length(), expectedCount)
                    for (i in 0 until limit) {
                        val v = arr.optString(i, "").trim()
                        if (v.isNotEmpty()) out[i] = v
                    }
                    if (out.isNotEmpty()) return out
                }
            } catch (_: Throwable) {
            }
        } else if (cleaned.startsWith("{")) {
            try {
                val obj = JSONObject(cleaned)
                // Choose a single indexing convention for the entire JSON object so sparse
                // 1-based objects (e.g. {"1":"A","3":"C"}) never fall back and copy "1" into "2".
                val zeroBased = obj.has("0") && !obj.has(expectedCount.toString())
                val out = LinkedHashMap<Int, String>()
                for (i in 0 until expectedCount) {
                    val key = if (zeroBased) i.toString() else (i + 1).toString()
                    if (!obj.has(key) || obj.isNull(key)) continue
                    val v = obj.optString(key, "").trim()
                    if (v.isNotEmpty()) out[i] = v
                }
                if (out.isNotEmpty()) return out
            } catch (_: Throwable) {
            }
        }

        // Strategy 4: Single item or exact non-blank line count match (only when source items are single-line)
        if (expectedCount == 1) {
            return mapOf(0 to cleaned)
        }
        if (allowPlainLineFallback) {
            val nonBlankLines = cleaned.lines().map { it.trim() }.filter { it.isNotEmpty() }
            if (nonBlankLines.size == expectedCount) {
                val out = LinkedHashMap<Int, String>(expectedCount)
                for (i in 0 until expectedCount) {
                    out[i] = nonBlankLines[i]
                }
                return out
            }
        }
        return emptyMap()
    }

    internal fun canonicalForDupCheck(text: String): String {
        val sb = StringBuilder(text.length)
        for (ch in text) {
            if (ch.isWhitespace()) continue
            if (ch in "「」『』“”‘’\"'（）()【】[]《》〈〉。．.！!？?、，,：:；;…・～~—―‐-–_♪★☆♡♥") continue
            sb.append(ch.lowercaseChar())
        }
        return sb.toString()
    }

    internal fun charOverlapRatio(a: String, b: String): Double {
        if (a.isEmpty() || b.isEmpty()) return 0.0
        if (a == b) return 1.0
        val counts = HashMap<Char, Int>(a.length)
        for (ch in a) {
            counts[ch] = (counts[ch] ?: 0) + 1
        }
        var shared = 0
        for (ch in b) {
            val left = counts[ch] ?: 0
            if (left > 0) {
                shared++
                counts[ch] = left - 1
            }
        }
        return (2.0 * shared) / (a.length + b.length).toDouble()
    }

    private fun stripOuterQuotes(s: String): String {
        var t = s.trim()
        while (t.length >= 2) {
            val first = t.first()
            val last = t.last()
            val matched = (first == '「' && last == '」') ||
                (first == '『' && last == '』') ||
                (first == '“' && last == '”') ||
                (first == '（' && last == '）') ||
                (first == '(' && last == ')') ||
                (first == '"' && last == '"') ||
                (first == '\'' && last == '\'')
            if (!matched) break
            t = t.substring(1, t.length - 1).trim()
        }
        return t
    }

    private fun isWholeTextDoubled(text: String): Boolean {
        val unified = text.replace("\r\n", "\n").replace('\r', '\n').trim()
        if (unified.isEmpty()) return false
        val lines = unified.lines().map { it.trim() }.filter { it.isNotEmpty() }
        if (lines.size >= 2 && lines.size % 2 == 0) {
            val half = lines.size / 2
            var allMatch = true
            var totalLen = 0
            for (i in 0 until half) {
                val c1 = canonicalForDupCheck(lines[i])
                val c2 = canonicalForDupCheck(lines[i + half])
                if (c1.isEmpty() || c1 != c2) {
                    allMatch = false
                    break
                }
                totalLen += c1.length
            }
            if (allMatch && totalLen >= 2) return true
        }
        val inner = stripOuterQuotes(unified)
        val canon = canonicalForDupCheck(inner)
        if (canon.length >= 4 && canon.length % 2 == 0) {
            val half = canon.length / 2
            if (canon.substring(0, half) == canon.substring(half)) {
                return true
            }
        }
        return false
    }

    private fun sourceHasAdjacentRepeatedLine(source: String): Boolean {
        val lines = source.replace("\r\n", "\n").replace('\r', '\n')
            .lines().map { canonicalForDupCheck(it) }.filter { it.isNotEmpty() }
        for (i in 1 until lines.size) {
            if (lines[i] == lines[i - 1]) return true
        }
        return false
    }

    private fun sourceHasBuiltInRepetition(source: String): Boolean {
        if (isWholeTextDoubled(source) || sourceHasAdjacentRepeatedLine(source)) return true
        val tokens = source.split(SOURCE_SPLIT_REGEX)
            .map { canonicalForDupCheck(it) }
            .filter { it.length >= 2 }
        for (i in 1 until tokens.size) {
            if (tokens[i] == tokens[i - 1]) return true
        }
        return false
    }

    private fun collapseSingleLineDoubling(line: String): String {
        var cur = line.trim()
        repeat(2) {
            val collapsed = collapseSingleLineDoublingOnce(cur)
            if (collapsed == cur) return cur
            cur = collapsed
        }
        return cur
    }

    private fun matchingClosingQuote(open: Char): Char? = when (open) {
        '「' -> '」'
        '『' -> '』'
        '“' -> '”'
        '（' -> '）'
        '(' -> ')'
        '"' -> '"'
        '\'' -> '\''
        else -> null
    }

    private fun hasQuestionMood(text: String): Boolean =
        text.contains('?') || text.contains('？')

    private fun collapseSingleLineDoublingOnce(line: String): String {
        val trimmed = line.trim()
        if (trimmed.length < 4) return trimmed

        // If the entire line is wrapped in a single matching outer quote pair whose interior
        // does not close early (e.g. "「什么啊那是！什么啊那是！」"), deduplicate the interior
        // and preserve the enclosing quotes.
        val expectedClose = matchingClosingQuote(trimmed.first())
        if (expectedClose != null && trimmed.last() == expectedClose && trimmed.length >= 6) {
            val inner = trimmed.substring(1, trimmed.length - 1)
            if (inner.indexOf(expectedClose) < 0) {
                val collapsedInner = collapseSingleLineDoublingOnce(inner)
                if (collapsedInner != inner.trim()) {
                    return "${trimmed.first()}$collapsedInner$expectedClose"
                }
            }
        }

        // Collect plausible split indices where a duplicated sentence/clause could meet.
        val splitCandidates = LinkedHashSet<Int>()
        for (i in 1 until trimmed.length) {
            val prev = trimmed[i - 1]
            val next = trimmed[i]
            val afterQuoteClose = prev in "」』”’”）)】\"'"
            val afterSentenceEnd = prev in "。．.！!？?…"
            val beforeQuoteOpen = next in "「『“‘“（(【\"'"
            if ((afterQuoteClose && (beforeQuoteOpen || next.isWhitespace())) ||
                (afterSentenceEnd && !next.let { it in "。．.！!？?…」』”’”）)】\"'" }) ||
                prev.isWhitespace()
            ) {
                splitCandidates.add(i)
            }
        }
        // Also check exact midpoint for unpunctuated/unspaced concatenations ("快逃吧快逃吧").
        if (trimmed.length % 2 == 0) {
            splitCandidates.add(trimmed.length / 2)
        }

        for (split in splitCandidates) {
            val left = trimmed.substring(0, split).trim()
            val right = trimmed.substring(split).trim()
            if (left.isEmpty() || right.isEmpty()) continue
            if (hasQuestionMood(left) != hasQuestionMood(right)) continue
            val cl = canonicalForDupCheck(left)
            val cr = canonicalForDupCheck(right)
            if (cl.isEmpty() || cl != cr) continue
            val hasClauseEnd = left.last() in "」』”’”）)】。．.！!？?\"'"
            val minLen = if (hasClauseEnd) 2 else 3
            if (cl.length >= minLen) {
                val leftOpen = matchingClosingQuote(left.first())
                return if (leftOpen != null && !left.contains(leftOpen) && right.last() == leftOpen) {
                    left + leftOpen
                } else {
                    left
                }
            }
        }
        return trimmed
    }

    private fun collapseAdjacentDuplicateCommaClauses(line: String): String {
        val matches = COMMA_CLAUSE_REGEX.findAll(line).toList()
        if (matches.size < 2) return line
        val sb = StringBuilder(line.length)
        var cursor = 0
        var prevCanon = ""
        var prevQuestion = false
        var droppedAny = false
        for (m in matches) {
            val gap = if (m.range.first > cursor) line.substring(cursor, m.range.first) else ""
            val seg = m.value
            val canon = canonicalForDupCheck(seg)
            val q = hasQuestionMood(seg)
            val isAdjacentDup = gap.isBlank() && canon.length >= 4 && canon == prevCanon && q == prevQuestion
            if (isAdjacentDup) {
                droppedAny = true
            } else {
                sb.append(gap).append(seg)
                prevCanon = canon
                prevQuestion = q
            }
            cursor = m.range.last + 1
        }
        if (!droppedAny) return line
        if (cursor < line.length) {
            sb.append(line.substring(cursor))
        }
        return sb.toString().trim()
    }

    private fun collapseAdjacentDuplicateSentences(line: String): String {
        val matches = SENTENCE_SEGMENT_REGEX.findAll(line).toList()
        val afterSentences = if (matches.size < 2) {
            line
        } else {
            val sb = StringBuilder(line.length)
            var cursor = 0
            var prevCanon = ""
            var prevQuestion = false
            var droppedAny = false
            for (m in matches) {
                val gap = if (m.range.first > cursor) line.substring(cursor, m.range.first) else ""
                val seg = m.value
                val canon = canonicalForDupCheck(seg)
                val q = hasQuestionMood(seg)
                val isAdjacentDup = gap.isBlank() && canon.length >= 4 && canon == prevCanon && q == prevQuestion
                if (isAdjacentDup) {
                    droppedAny = true
                } else {
                    sb.append(gap).append(seg)
                    prevCanon = canon
                    prevQuestion = q
                }
                cursor = m.range.last + 1
            }
            if (!droppedAny) {
                line
            } else {
                if (cursor < line.length) {
                    sb.append(line.substring(cursor))
                }
                sb.toString().trim()
            }
        }
        return collapseAdjacentDuplicateCommaClauses(afterSentences)
    }

    /**
     * Removes accidental LLM self-duplication (repeated identical lines, doubled sentences such as
     * `"「快逃！」「快逃！」"` or `"别过来！\n别过来！"`, or adjacent repeated sentences) while
     * preserving genuinely repetitive source text (e.g. `"「ハァ……ハァ……」"`, `"「だめ、だめ！」"`)
     * and question/answer pairs differing in punctuation (`"Really?"` / `"Really!"`).
     */
    fun sanitizeSingleTranslation(sourceText: String, rawTranslated: String): String {
        val normalized = rawTranslated.replace("\r\n", "\n").replace('\r', '\n').trim()
        if (normalized.isEmpty()) return ""

        val sourceWholeDoubled = isWholeTextDoubled(sourceText)
        val sourceLineDup = sourceHasAdjacentRepeatedLine(sourceText)
        val sourceAnyRep = sourceHasBuiltInRepetition(sourceText)

        var lines = normalized.lines().map { it.trim() }.filter { it.isNotEmpty() }
        if (lines.isEmpty()) return ""

        // Pass 1: Whole multi-line block repeated verbatim (e.g. 2 lines repeated into 4 lines,
        // or 1 line repeated into 2 lines). Preserve question/answer pairs differing in '?'/'？'.
        if (!sourceWholeDoubled && lines.size >= 2 && lines.size % 2 == 0) {
            val half = lines.size / 2
            var matchesAll = true
            var canonTotal = 0
            for (i in 0 until half) {
                if (hasQuestionMood(lines[i]) != hasQuestionMood(lines[i + half])) {
                    matchesAll = false
                    break
                }
                val c1 = canonicalForDupCheck(lines[i])
                val c2 = canonicalForDupCheck(lines[i + half])
                if (c1.isEmpty() || c1 != c2) {
                    matchesAll = false
                    break
                }
                canonTotal += c1.length
            }
            if (matchesAll && canonTotal >= 2) {
                lines = lines.subList(0, half)
            }
        }

        // Pass 2: Consecutive identical lines inside a multi-line output.
        if (!sourceLineDup && lines.size >= 2) {
            val deduped = ArrayList<String>(lines.size)
            var prevCanon = ""
            var prevQuestion = false
            for (l in lines) {
                val c = canonicalForDupCheck(l)
                val q = hasQuestionMood(l)
                if (c.length >= 2 && c == prevCanon && q == prevQuestion) continue
                deduped.add(l)
                prevCanon = c
                prevQuestion = q
            }
            if (deduped.isNotEmpty()) {
                lines = deduped
            }
        }

        // Pass 3 & 4: Per-line whole doubling and adjacent duplicate sentences.
        // Skip per-line collapse whenever the source contains built-in repetition so an
        // intentionally repeated line inside a multi-line passage is never shortened.
        val cleanedLines = lines.map { line ->
            var s = if (!sourceWholeDoubled && !sourceAnyRep) collapseSingleLineDoubling(line) else line
            if (!sourceAnyRep) {
                s = collapseAdjacentDuplicateSentences(s)
            }
            s
        }.filter { it.isNotEmpty() }

        val joined = cleanedLines.joinToString("\n").trim()
        return if (joined.isNotEmpty()) joined else normalized
    }

    internal fun isIncompleteTrailingClause(text: String): Boolean {
        val trimmed = text.trim()
        if (trimmed.isEmpty()) return false
        val last = trimmed.last()
        if (last in "、，,:：;；—―ー-～~") return true
        // Unclosed opening dialogue / parenthetical bracket strongly signals a multi-line split.
        if (trimmed.count { it == '「' } > trimmed.count { it == '」' }) return true
        if (trimmed.count { it == '『' } > trimmed.count { it == '』' }) return true
        if (trimmed.count { it == '（' } > trimmed.count { it == '）' }) return true
        if (trimmed.count { it == '(' } > trimmed.count { it == ')' }) return true
        // Japanese mid-sentence conjunctive endings without sentence-closing punctuation.
        if (last !in "。．.！!？?」』”’”）)】\"'") {
            val canon = canonicalForDupCheck(trimmed)
            if (canon.length >= 5) {
                val trailingJpClauses = listOf(
                    "て", "で", "が", "は", "を", "に", "の", "と",
                    "から", "けど", "けれど", "ので", "のに", "ながら", "たり", "れば"
                )
                if (trailingJpClauses.any { trimmed.endsWith(it) }) {
                    return true
                }
            }
        }
        return false
    }

    internal data class LeadingClause(
        val clause: String,
        val separator: String,
        val remainder: String
    ) {
        val clauseWithSeparator: String get() = "$clause$separator"
    }

    internal fun extractLeadingClause(text: String): LeadingClause? {
        val trimmed = text.trim()
        if (trimmed.length < 4) return null
        for (i in 1 until trimmed.length) {
            val ch = trimmed[i]
            if (ch in "，,、。．.！!？?；;：:\n") {
                var sepEnd = i + 1
                while (sepEnd < trimmed.length && trimmed[sepEnd] in "，,、。．.！!？?；;：:\n") {
                    sepEnd++
                }
                val lead = trimmed.substring(0, i).trim()
                val sep = trimmed.substring(i, sepEnd)
                val rem = trimmed.substring(sepEnd).trimStart(' ', '\t', '　', '，', ',', '、', '；', ';', '：', ':', '\n')
                if (lead.isNotEmpty() && rem.isNotEmpty()) {
                    return LeadingClause(lead, sep, rem)
                }
            }
        }
        return null
    }

    internal fun extractTrailingClause(text: String): Pair<String, String>? {
        val trimmed = text.trim()
        if (trimmed.length < 4) return null
        for (i in trimmed.length - 2 downTo 1) {
            val ch = trimmed[i]
            if (ch in "，,、。．.！!？?；;：:\n") {
                val head = trimmed.substring(0, i).trim()
                val tail = trimmed.substring(i + 1).trim()
                if (head.isNotEmpty() && tail.isNotEmpty()) {
                    return head to tail
                }
            }
        }
        return null
    }

    private fun countCjkChars(text: String): Int {
        var count = 0
        for (ch in text) {
            if ((ch in '\u3040'..'\u30FF') || (ch in '\u4E00'..'\u9FFF') || (ch in '\uAC00'..'\uD7AF')) {
                count++
            }
        }
        return count
    }

    private fun isSubstantialClauseForEcho(canon: String, fuzzy: Boolean): Boolean {
        val cjk = countCjkChars(canon)
        return if (fuzzy) {
            (cjk >= 5 && canon.length >= 5) || canon.length >= 10
        } else {
            (cjk >= 4 && canon.length >= 4) || canon.length >= 8
        }
    }

    private val latinNegationRegex = Regex(
        "(?i)\\b(?:not|no|never|none|neither|nor|without|don't|doesn't|didn't|won't|wouldn't|can't|cannot|couldn't|shouldn't|isn't|aren't|wasn't|weren't|haven't|hasn't|hadn't)\\b"
    )

    private fun countNegationMarkers(text: String): Int {
        var count = 0
        for (ch in text) {
            if (ch in "不没沒非无無别別勿莫未否") {
                count++
            }
        }
        var idx = 0
        while (true) {
            val hit = text.indexOf("ない", idx)
            if (hit < 0) break
            count++
            idx = hit + 2
        }
        count += latinNegationRegex.findAll(text).count()
        return count
    }

    internal fun hasNegationDifference(a: String, b: String): Boolean =
        countNegationMarkers(a) != countNegationMarkers(b)

    /**
     * Returns true when the model appears to have echoed the immediately preceding history turn
     * (either verbatim or as a leaked leading clause, exact or lightly paraphrased) even though
     * [sourceText] is distinct from that turn.
     */
    fun isContextEchoDuplicate(
        sourceText: String,
        translatedText: String,
        recentHistory: List<Pair<String, String>>
    ): Boolean {
        if (recentHistory.isEmpty()) return false
        val cSrc = canonicalForDupCheck(sourceText)
        val cDst = canonicalForDupCheck(translatedText)
        if (cSrc.isEmpty() || cDst.isEmpty()) return false
        val firstLine = translatedText.replace("\r\n", "\n").substringBefore('\n')
        val firstLineCanon = canonicalForDupCheck(firstLine)
        val leadingClause = extractLeadingClause(translatedText)
        val leadRaw = leadingClause?.clause.orEmpty()
        val leadWithSep = leadingClause?.clauseWithSeparator.orEmpty()
        val cLead = canonicalForDupCheck(leadRaw)
        val cLeadRem = leadingClause?.remainder?.let { canonicalForDupCheck(it) }.orEmpty()

        for ((prevSrc, prevDst) in recentHistory.takeLast(2)) {
            val cPrevSrc = canonicalForDupCheck(prevSrc)
            val cPrevDst = canonicalForDupCheck(prevDst)
            if (cPrevSrc.isEmpty() || cPrevDst.isEmpty()) continue
            val srcOverlap = charOverlapRatio(cSrc, cPrevSrc)
            if (cSrc == cPrevSrc || srcOverlap >= 0.65) continue

            if (cPrevDst.length >= 4 && cDst == cPrevDst &&
                hasQuestionMood(translatedText) == hasQuestionMood(prevDst)
            ) {
                return true
            }
            if (cDst.length > cPrevDst.length + 1 && cDst.startsWith(cPrevDst) && !cSrc.startsWith(cPrevSrc)) {
                val questionMoodMismatch = leadingClause != null &&
                    cLead == cPrevDst &&
                    hasQuestionMood(leadWithSep) != hasQuestionMood(prevDst)
                if (!questionMoodMismatch && (cPrevDst.length >= 5 ||
                        (isSubstantialClauseForEcho(cPrevDst, fuzzy = false) &&
                            hasClauseBoundaryAfterPrefix(translatedText, cPrevDst.length)))
                ) {
                    return true
                }
            }
            if (translatedText.contains('\n') &&
                isSubstantialClauseForEcho(cPrevDst, fuzzy = false) &&
                firstLineCanon == cPrevDst &&
                hasQuestionMood(firstLine) == hasQuestionMood(prevDst)
            ) {
                return true
            }
            // Catch lightly paraphrased leading-clause echoes (e.g. prev="马鲁什这么说着，" followed by
            // "马鲁什这样说着，眼里泛着泪光走进了房间。") while preserving negated/opposite clauses
            // (e.g. "我喜欢你。" followed by "我不喜欢你，别再和我说话。") and short interjections.
            if (isSubstantialClauseForEcho(cLead, fuzzy = true) &&
                isSubstantialClauseForEcho(cPrevDst, fuzzy = true) &&
                cLeadRem.length >= 2 &&
                srcOverlap < 0.55 && !cSrc.startsWith(cPrevSrc) &&
                !hasNegationDifference(leadRaw, prevDst) &&
                hasQuestionMood(leadWithSep) == hasQuestionMood(prevDst) &&
                charOverlapRatio(cLead, cPrevDst) >= 0.78
            ) {
                return true
            }
        }
        return false
    }

    /**
     * When [translatedText] starts with a clause-bounded echo of the immediately preceding line
     * in [recentHistory], returns the remaining non-duplicated tail cleanly. Never strips short
     * interjections or clauses whose negation polarity / question mood differs from [recentHistory].
     */
    fun stripLeakedContextPrefix(
        sourceText: String,
        translatedText: String,
        recentHistory: List<Pair<String, String>>
    ): String? {
        if (recentHistory.isEmpty()) return null
        val cSrc = canonicalForDupCheck(sourceText)
        val cDst = canonicalForDupCheck(translatedText)
        if (cSrc.isEmpty() || cDst.isEmpty()) return null
        val leadingClause = extractLeadingClause(translatedText) ?: return null
        val lead = leadingClause.clause
        val leadWithSep = leadingClause.clauseWithSeparator
        val rem = leadingClause.remainder.trim()
        val cLead = canonicalForDupCheck(lead)
        val cRem = canonicalForDupCheck(rem)
        if (!isSubstantialClauseForEcho(cLead, fuzzy = false) || cRem.length < 2) return null

        for ((prevSrc, prevDst) in recentHistory.takeLast(2)) {
            val cPrevSrc = canonicalForDupCheck(prevSrc)
            val cPrevDst = canonicalForDupCheck(prevDst)
            if (cPrevSrc.isEmpty() || cPrevDst.isEmpty()) continue
            val srcOverlap = charOverlapRatio(cSrc, cPrevSrc)
            if (cSrc == cPrevSrc || srcOverlap >= 0.55 || cSrc.startsWith(cPrevSrc)) continue
            if (hasNegationDifference(lead, prevDst) || hasQuestionMood(leadWithSep) != hasQuestionMood(prevDst)) continue

            val exactClauseEcho = cLead == cPrevDst && isSubstantialClauseForEcho(cPrevDst, fuzzy = false)
            val fuzzyClauseEcho = isSubstantialClauseForEcho(cLead, fuzzy = true) &&
                isSubstantialClauseForEcho(cPrevDst, fuzzy = true) &&
                charOverlapRatio(cLead, cPrevDst) >= 0.78
            if (!exactClauseEcho && !fuzzyClauseEcho) continue

            val trimmedFull = translatedText.trim()
            val open = trimmedFull.firstOrNull()
            val close = open?.let { matchingClosingQuote(it) }
            val prevLeftUnclosed = open != null && close != null &&
                prevDst.count { it == open } > prevDst.count { it == close }
            return if (open != null && close != null && !prevLeftUnclosed &&
                rem.endsWith(close) && !rem.contains(open)
            ) {
                "$open$rem"
            } else {
                rem
            }
        }
        return null
    }

    private fun hasClauseBoundaryAfterPrefix(fullText: String, prefixCanonLen: Int): Boolean {
        var seen = 0
        for (idx in fullText.indices) {
            val ch = fullText[idx]
            val isIgnored = ch.isWhitespace() ||
                ch in "「」『』“”‘’\"'（）()【】[]《》〈〉。．.！!？?、，,：:；;…・～~—―‐-–_♪★☆♡♥"
            if (!isIgnored) {
                seen++
                if (seen == prefixCanonLen) {
                    for (k in idx + 1 until fullText.length) {
                        val next = fullText[k]
                        if (next in "\n。．.！!？?，,、：:；;」』”’）)") return true
                        if (!next.isWhitespace()) return false
                    }
                    return false
                }
            }
        }
        return false
    }

    private fun hasClauseBoundaryBeforeSuffix(fullText: String, suffixCanonLen: Int): Boolean {
        var seen = 0
        for (idx in fullText.length - 1 downTo 0) {
            val ch = fullText[idx]
            val isIgnored = ch.isWhitespace() ||
                ch in "「」『』“”‘’\"'（）()【】[]《》〈〉。．.！!？?、，,：:；;…・～~—―‐-–_♪★☆♡♥"
            if (!isIgnored) {
                seen++
                if (seen == suffixCanonLen) {
                    for (k in idx - 1 downTo 0) {
                        val prev = fullText[k]
                        if (prev in "\n。．.！!？?，,、：:；;「『“‘（(") return true
                        if (!prev.isWhitespace()) return false
                    }
                    return false
                }
            }
        }
        return false
    }

    /**
     * Sanitizes parsed batch translations and drops cross-item duplicate/merged items where two
     * distinct source lines accidentally received the identical translation (or where an item
     * swallowed its neighbor's translation across a clause/sentence boundary), so poisoned items
     * are never cached and will instead be cleanly translated on demand.
     */
    fun sanitizeBatchTranslations(
        sources: List<String>,
        parsed: Map<Int, String>
    ): Map<Int, String> {
        if (parsed.isEmpty()) return emptyMap()
        val cleaned = LinkedHashMap<Int, String>(parsed.size)
        for ((idx, raw) in parsed) {
            if (idx !in sources.indices) continue
            val sanitized = sanitizeSingleTranslation(sources[idx], raw)
            if (sanitized.isNotEmpty()) {
                cleaned[idx] = sanitized
            }
        }
        if (cleaned.size < 2) return cleaned

        val srcCanon = sources.map { canonicalForDupCheck(it) }
        val dstCanon = HashMap<Int, String>(cleaned.size)
        for ((idx, tr) in cleaned) {
            dstCanon[idx] = canonicalForDupCheck(tr)
        }

        val rejected = HashSet<Int>()
        val keys = cleaned.keys.sorted()
        for (a in keys.indices) {
            val i = keys[a]
            val trI = cleaned[i].orEmpty()
            val cDstI = dstCanon[i].orEmpty()
            val cSrcI = srcCanon[i]
            if (cDstI.isEmpty() || cSrcI.isEmpty()) continue
            for (b in a + 1 until keys.size) {
                val j = keys[b]
                val trJ = cleaned[j].orEmpty()
                val cDstJ = dstCanon[j].orEmpty()
                val cSrcJ = srcCanon[j]
                if (cDstJ.isEmpty() || cSrcJ.isEmpty()) continue
                val srcSim = charOverlapRatio(cSrcI, cSrcJ)
                if (cSrcI == cSrcJ || srcSim >= 0.65) continue

                if (cDstI == cDstJ) {
                    if ((j == i + 1 && cDstI.length >= 4) ||
                        (j > i + 1 && cDstI.length >= 8 && srcSim < 0.50)
                    ) {
                        rejected.add(i)
                        rejected.add(j)
                    }
                } else if (j == i + 1) {
                    // Only treat adjacent prefix/suffix containment or fuzzy clause echo as a batch
                    // merge leak when separated by a real clause/sentence/line boundary (never
                    // reject short interjections or negated/opposite pairs like "我喜欢你" / "我不喜欢你").
                    val leadJ = extractLeadingClause(trJ)
                    val leadJRaw = leadJ?.clause.orEmpty()
                    val leadJWithSep = leadJ?.clauseWithSeparator.orEmpty()
                    val cLeadJ = canonicalForDupCheck(leadJRaw)
                    val cLeadJRem = leadJ?.remainder?.let { canonicalForDupCheck(it) }.orEmpty()
                    val tailI = extractTrailingClause(trI)
                    val tailIRaw = tailI?.second.orEmpty()
                    val cTailI = canonicalForDupCheck(tailIRaw)
                    val cTailIHead = tailI?.first?.let { canonicalForDupCheck(it) }.orEmpty()

                    if (isSubstantialClauseForEcho(cDstI, fuzzy = false) && cDstJ.length > cDstI.length + 1 &&
                        cDstJ.startsWith(cDstI) && !cSrcJ.startsWith(cSrcI) &&
                        hasClauseBoundaryAfterPrefix(trJ, cDstI.length) &&
                        !(leadJ != null && cLeadJ == cDstI && hasQuestionMood(leadJWithSep) != hasQuestionMood(trI))
                    ) {
                        rejected.add(j)
                    } else if (isSubstantialClauseForEcho(cDstJ, fuzzy = false) && cDstI.length > cDstJ.length + 1 &&
                        cDstI.endsWith(cDstJ) && !cSrcI.endsWith(cSrcJ) &&
                        hasClauseBoundaryBeforeSuffix(trI, cDstJ.length) &&
                        !(tailI != null && cTailI == cDstJ && hasQuestionMood(tailIRaw) != hasQuestionMood(trJ))
                    ) {
                        rejected.add(i)
                    } else if (srcSim < 0.50 &&
                        isSubstantialClauseForEcho(cDstI, fuzzy = true) &&
                        isSubstantialClauseForEcho(cLeadJ, fuzzy = true) &&
                        cLeadJRem.length >= 2 && !cSrcJ.startsWith(cSrcI) &&
                        !hasNegationDifference(leadJRaw, trI) &&
                        hasQuestionMood(leadJWithSep) == hasQuestionMood(trI) &&
                        charOverlapRatio(cLeadJ, cDstI) >= 0.78
                    ) {
                        rejected.add(j)
                    } else if (srcSim < 0.50 &&
                        isSubstantialClauseForEcho(cDstJ, fuzzy = true) &&
                        isSubstantialClauseForEcho(cTailI, fuzzy = true) &&
                        cTailIHead.length >= 2 && !cSrcI.endsWith(cSrcJ) &&
                        !hasNegationDifference(tailIRaw, trJ) &&
                        hasQuestionMood(tailIRaw) == hasQuestionMood(trJ) &&
                        charOverlapRatio(cTailI, cDstJ) >= 0.78
                    ) {
                        rejected.add(i)
                    }
                }
            }
        }

        if (rejected.isEmpty()) return cleaned
        val out = LinkedHashMap<Int, String>(cleaned.size - rejected.size)
        for ((idx, tr) in cleaned) {
            if (idx !in rejected) {
                out[idx] = tr
            }
        }
        return out
    }

    fun extractTranslatedText(responseJson: String): String {
        val root = try {
            JSONObject(responseJson)
        } catch (e: Throwable) {
            throw TranslateException(0, "API 返回内容不是有效 JSON", e)
        }
        val choices = root.optJSONArray("choices")
        if (choices == null || choices.length() == 0) {
            val apiError = extractApiErrorMessage(root)
            throw TranslateException(0, apiError ?: "API 未返回翻译结果（choices 为空）")
        }
        val first = choices.optJSONObject(0)
            ?: throw TranslateException(0, "API 返回的 choices[0] 无效")
        val finishReason = first.opt("finish_reason")
        if (finishReason is String &&
            (finishReason.equals("length", ignoreCase = true) ||
                finishReason.equals("content_filter", ignoreCase = true))
        ) {
            throw TranslateException(0, "API 响应被长度或内容策略截断 ($finishReason)")
        }
        val msg = first.optJSONObject("message")
        val rawContent: String = when {
            msg != null -> extractMessageContent(msg)
            first.has("text") -> first.optString("text", "")
            else -> ""
        }
        val cleaned = cleanModelOutput(rawContent)
        if (cleaned.isEmpty()) {
            throw TranslateException(0, "API 返回了空译文")
        }
        return cleaned
    }

    internal fun cleanModelOutput(raw: String): String {
        var text = raw.replace("\r\n", "\n").replace('\r', '\n').trim()
        // Strip <think>...</think> or <thought>...</thought> reasoning blocks produced by reasoning models
        text = text.replace(THINK_BLOCK_REGEX, "").trim()
        if (text.startsWith("```") && text.endsWith("```") && text.length >= 6) {
            val firstNl = text.indexOf('\n')
            if (firstNl in 3 until text.length - 3) {
                text = text.substring(firstNl + 1, text.length - 3).trim()
            }
        }
        return text
    }

    internal fun stripThinkBlocksForStreaming(raw: String): String {
        var text = raw.replace("\r\n", "\n").replace('\r', '\n')
        text = text.replace(THINK_BLOCK_REGEX, "")
        val openMatch = UNCLOSED_THINK_OPEN_REGEX.find(text)
        if (openMatch != null) {
            text = text.substring(0, openMatch.range.first)
        } else {
            // Hold back a trailing partial prefix of "<think>" or "<thought>" until the next token
            // clarifies whether a reasoning tag is opening.
            val lastLt = text.lastIndexOf('<')
            if (lastLt >= 0 && text.length - lastLt <= 8) {
                val tail = text.substring(lastLt).lowercase(Locale.ROOT)
                if ("<think>".startsWith(tail) || "<thought>".startsWith(tail)) {
                    text = text.substring(0, lastLt)
                }
            }
        }
        text = text.trimStart()
        if (text.startsWith("```")) {
            val firstNl = text.indexOf('\n')
            if (firstNl < 0) return ""
            text = text.substring(firstNl + 1)
            if (text.trimEnd().endsWith("```")) {
                text = text.trimEnd().removeSuffix("```")
            }
        }
        return text.trim()
    }

    private fun extractDeltaContent(delta: JSONObject): String {
        // Read only `content`, deliberately ignoring `reasoning_content` / `reasoning` / `thought`.
        val raw = delta.opt("content") ?: return ""
        if (raw === JSONObject.NULL) return ""
        if (raw is String) return raw
        if (raw is JSONArray) {
            val sb = StringBuilder()
            for (i in 0 until raw.length()) {
                val part = raw.optJSONObject(i) ?: continue
                val type = part.optString("type", "")
                if (type.equals("reasoning", ignoreCase = true) ||
                    type.equals("thinking", ignoreCase = true) ||
                    type.equals("thought", ignoreCase = true)
                ) {
                    continue
                }
                val t = part.optString("text", "")
                if (t.isNotEmpty()) sb.append(t)
            }
            return sb.toString()
        }
        return ""
    }

    internal fun parseSseStream(
        input: java.io.InputStream,
        contentType: String?,
        cancelHandle: CancelHandle?,
        throttleNs: Long = STREAM_PARTIAL_THROTTLE_NS,
        nanoTimeProvider: () -> Long = { System.nanoTime() },
        onPartial: (String) -> Unit
    ): Pair<String, Boolean> {
        val ct = contentType?.lowercase(Locale.ROOT).orEmpty()
        if ((ct.contains("application/json") || ct.contains("text/json")) &&
            !ct.contains("text/event-stream")
        ) {
            val body = readBoundedUtf8(input)
            if (cancelHandle?.cancelled == true) {
                throw TranslateException(0, "已取消")
            }
            val cleaned = extractTranslatedText(body)
            if (cleaned.isNotEmpty()) {
                onPartial(cleaned)
            }
            return cleaned to (body.length < MAX_RESPONSE_BYTES)
        }

        val reader = BufferedReader(InputStreamReader(input, Charsets.UTF_8))
        var sseDetected = ct.contains("text/event-stream")
        var totalCharsRead = 0
        val rawBuilder = StringBuilder()
        var jsonFallbackBuilder: StringBuilder? = null
        var lastEmitNs = 0L
        var lastEmitted = ""
        var reachedEof = false
        var streamCompleted = false
        var isErrorEvent = false

        while (true) {
            if (cancelHandle?.cancelled == true) {
                throw TranslateException(0, "已取消")
            }
            val line = reader.readLine()
            if (line == null) {
                reachedEof = true
                break
            }
            totalCharsRead += line.length + 1
            if (totalCharsRead > MAX_SSE_BYTES) break

            if (!sseDetected) {
                val fallback = jsonFallbackBuilder
                if (fallback != null) {
                    if (fallback.length < MAX_RESPONSE_BYTES) {
                        val remaining = MAX_RESPONSE_BYTES - fallback.length
                        fallback.append('\n')
                        if (remaining > 1) {
                            fallback.append(line.take(remaining - 1))
                        }
                    }
                    continue
                }
                val trimmed = line.trim()
                if (trimmed.isEmpty()) continue
                if (trimmed.startsWith("data:") || trimmed.startsWith(":") ||
                    trimmed.startsWith("event:") || trimmed.startsWith("id:") ||
                    trimmed.startsWith("retry:")
                ) {
                    sseDetected = true
                } else if (trimmed.startsWith("{") || trimmed.startsWith("[")) {
                    jsonFallbackBuilder = StringBuilder(trimmed.take(MAX_RESPONSE_BYTES))
                    continue
                } else {
                    continue
                }
            }

            if (line.isEmpty()) {
                isErrorEvent = false
                continue
            }
            if (line.startsWith(":")) continue
            if (line.startsWith("event:", ignoreCase = true)) {
                isErrorEvent = line.substring(6).trim().equals("error", ignoreCase = true)
                continue
            }
            if (!line.startsWith("data:")) continue

            val payload = line.substring(5).trim()
            if (payload.isEmpty()) continue
            if (payload == "[DONE]") {
                if (isErrorEvent) {
                    throw TranslateException(0, "API 流式返回错误事件")
                }
                streamCompleted = true
                // Best-effort non-blocking drain of any already-buffered trailing bytes so
                // HttpURLConnection can reuse the keep-alive socket without ever blocking on a
                // proxy that leaves the response body open after [DONE].
                try {
                    var drained = 0
                    while (drained < 4096 && reader.ready()) {
                        if (cancelHandle?.cancelled == true) break
                        val trailing = reader.readLine()
                        if (trailing == null) {
                            reachedEof = true
                            break
                        }
                        drained += trailing.length + 1
                    }
                } catch (_: Throwable) {
                    // Best-effort drain failure must never invalidate an already-completed stream.
                }
                break
            }

            val obj = try {
                JSONObject(payload)
            } catch (_: Throwable) {
                if (isErrorEvent) {
                    throw TranslateException(0, "API 流式返回错误：$payload")
                }
                continue
            }
            val errVal = obj.opt("error")
            val hasTopLevelError = errVal != null && errVal !== JSONObject.NULL && errVal != false
            if (isErrorEvent || hasTopLevelError) {
                throw TranslateException(0, extractApiErrorMessage(obj) ?: "API 流式返回错误")
            }
            val choices = obj.optJSONArray("choices")
            if (choices == null || choices.length() == 0) {
                continue
            }
            val first = choices.optJSONObject(0) ?: continue
            val finishReason = first.opt("finish_reason")
            if (finishReason is String && finishReason.isNotEmpty()) {
                if (finishReason.equals("length", ignoreCase = true) ||
                    finishReason.equals("content_filter", ignoreCase = true)
                ) {
                    throw TranslateException(0, "流式响应被长度或内容策略截断 ($finishReason)")
                }
                streamCompleted = true
            }
            val delta = first.optJSONObject("delta")
            val chunk = when {
                delta != null -> extractDeltaContent(delta)
                first.optJSONObject("message") != null -> {
                    streamCompleted = true
                    extractMessageContent(first.getJSONObject("message"))
                }
                first.has("text") -> first.optString("text", "")
                else -> ""
            }
            if (chunk.isNotEmpty() && rawBuilder.length < MAX_RESPONSE_BYTES) {
                val allowed = minOf(chunk.length, MAX_RESPONSE_BYTES - rawBuilder.length)
                if (allowed > 0) {
                    rawBuilder.append(chunk, 0, allowed)
                }
                val partial = stripThinkBlocksForStreaming(rawBuilder.toString())
                if (partial.isNotEmpty() && partial != lastEmitted) {
                    val nowNs = nanoTimeProvider()
                    if (lastEmitted.isEmpty() || throttleNs <= 0L || (nowNs - lastEmitNs) >= throttleNs) {
                        lastEmitNs = nowNs
                        lastEmitted = partial
                        onPartial(partial)
                    }
                }
            }
        }

        if (cancelHandle?.cancelled == true) {
            throw TranslateException(0, "已取消")
        }
        val fallback = jsonFallbackBuilder
        if (fallback != null) {
            val cleaned = extractTranslatedText(fallback.toString())
            if (cleaned.isNotEmpty()) {
                onPartial(cleaned)
            }
            return cleaned to (reachedEof && fallback.length < MAX_RESPONSE_BYTES)
        }
        if (!streamCompleted) {
            throw TranslateException(0, "流式响应未完整结束")
        }
        val cleaned = cleanModelOutput(rawBuilder.toString())
        if (cleaned.isEmpty()) {
            throw TranslateException(0, "API 返回了空译文")
        }
        // On normal SSE completion ([DONE] or terminal finish_reason) within the byte budget, let
        // HttpURLConnection's stream.close() return the socket to the keep-alive pool instead of
        // forcing conn.disconnect().
        return cleaned to ((reachedEof || streamCompleted) && totalCharsRead < MAX_SSE_BYTES)
    }

    private fun extractMessageContent(msg: JSONObject): String {
        val raw = msg.opt("content") ?: return ""
        if (raw === JSONObject.NULL) return ""
        if (raw is String) return raw
        if (raw is JSONArray) {
            val sb = StringBuilder()
            for (i in 0 until raw.length()) {
                val part = raw.optJSONObject(i) ?: continue
                val t = part.optString("text", "")
                if (t.isNotEmpty()) sb.append(t)
            }
            return sb.toString()
        }
        return ""
    }

    private fun extractApiErrorMessage(root: JSONObject): String? {
        val errObj = root.optJSONObject("error")
        if (errObj != null) {
            val msg = errObj.optString("message", "").trim()
            if (msg.isNotEmpty()) return msg
        }
        val errStr = root.opt("error") as? String
        if (!errStr.isNullOrBlank()) return errStr.trim()
        val msg = root.optString("message", "").trim()
        return msg.ifEmpty { null }
    }

    internal fun extractApiErrorMessageFromBody(body: String): String? {
        val trimmed = body.trim()
        if (trimmed.isEmpty()) return null
        return try {
            if (trimmed.startsWith("[")) {
                val arr = JSONArray(trimmed)
                for (i in 0 until arr.length()) {
                    val obj = arr.optJSONObject(i) ?: continue
                    extractApiErrorMessage(obj)?.let { return it }
                }
                null
            } else {
                extractApiErrorMessage(JSONObject(trimmed))
            }
        } catch (_: Throwable) {
            null
        }
    }

    @JvmOverloads
    fun translate(
        config: AiTranslateConfig.EffectiveConfig,
        sourceText: String,
        recentHistory: List<Pair<String, String>> = emptyList(),
        cancelHandle: CancelHandle? = null,
        compact: Boolean = false
    ): TranslateResult {
        val history = requestHistory(config, recentHistory, compact)
        val baseBody = buildBodyWithHistory(config, sourceText, history, compact)
        val (body, elapsed) = executeChatWithFallback(config, baseBody, cancelHandle)
        val translated = sanitizeSingleTranslation(sourceText, extractTranslatedText(body))
        if (history.isEmpty() || cancelHandle?.cancelled == true ||
            !isContextEchoDuplicate(sourceText, translated, history)
        ) {
            return TranslateResult(translated, elapsed, verifiedStateless = history.isEmpty())
        }
        // An optional echo check must not discard an otherwise usable response on network failure.
        try {
            val retryBody = buildBodyWithHistory(config, sourceText, emptyList(), compact)
            val (retryResp, retryElapsed) = executeChatWithFallback(config, retryBody, cancelHandle)
            val verified = sanitizeSingleTranslation(sourceText, extractTranslatedText(retryResp))
            if (verified.isNotBlank()) return TranslateResult(verified, elapsed + retryElapsed, verifiedStateless = true)
        } catch (e: TranslateException) {
            if (cancelHandle?.cancelled == true) throw e
        }
        return TranslateResult(translated, elapsed, verificationFailed = true)
    }

    /**
     * Streams a single translation via OpenAI-compatible Server-Sent Events (`"stream": true`)
     * for low-latency Overlay / Subtitle display, invoking [onPartial] (throttled ~40ms) as
     * cleaned tokens arrive. Transparently parses non-SSE JSON responses and falls back to
     * `"stream": false` if the provider rejects streaming with HTTP 400/422.
     */
    @JvmOverloads
    fun translateStreaming(
        config: AiTranslateConfig.EffectiveConfig,
        sourceText: String,
        recentHistory: List<Pair<String, String>> = emptyList(),
        cancelHandle: CancelHandle? = null,
        compact: Boolean = false,
        onPartial: (String) -> Unit = {}
    ): TranslateResult {
        val history = requestHistory(config, recentHistory, compact)
        val compatKey = endpointCompatKey(config.apiBaseUrl, config.model)
        val allowStream = compatKey.isEmpty() || !streamingUnsupported.contains(compatKey)

        val (rawTranslated, elapsed) = if (allowStream) {
            val streamBody = buildBodyWithHistory(config, sourceText, history, compact, stream = true)
            try {
                executeWithCompatFallback(config, streamBody, cancelHandle) { payloadBytes ->
                    executeStreamingChatRequest(config, payloadBytes, cancelHandle, onPartial)
                }
            } catch (e: TranslateException) {
                if ((e.httpCode == 400 || e.httpCode == 422) && cancelHandle?.cancelled != true) {
                    val nonStreamBody = buildBodyWithHistory(config, sourceText, history, compact, stream = false)
                    val (body, fallbackElapsed) = executeChatWithFallback(config, nonStreamBody, cancelHandle)
                    if (compatKey.isNotEmpty()) {
                        streamingUnsupported.add(compatKey)
                    }
                    val cleaned = extractTranslatedText(body)
                    if (cleaned.isNotEmpty() && cancelHandle?.cancelled != true) {
                        onPartial(cleaned)
                    }
                    cleaned to fallbackElapsed
                } else {
                    throw e
                }
            }
        } else {
            val nonStreamBody = buildBodyWithHistory(config, sourceText, history, compact, stream = false)
            val (body, nonStreamElapsed) = executeChatWithFallback(config, nonStreamBody, cancelHandle)
            val cleaned = extractTranslatedText(body)
            if (cleaned.isNotEmpty() && cancelHandle?.cancelled != true) {
                onPartial(cleaned)
            }
            cleaned to nonStreamElapsed
        }

        val translated = sanitizeSingleTranslation(sourceText, rawTranslated)
        if (history.isEmpty() || cancelHandle?.cancelled == true ||
            !isContextEchoDuplicate(sourceText, translated, history)
        ) {
            return TranslateResult(translated, elapsed, verifiedStateless = history.isEmpty())
        }
        // An optional echo check must not discard an otherwise usable response on network failure.
        try {
            val retryBody = buildBodyWithHistory(config, sourceText, emptyList(), compact, stream = false)
            val (retryResp, retryElapsed) = executeChatWithFallback(config, retryBody, cancelHandle)
            val verified = sanitizeSingleTranslation(sourceText, extractTranslatedText(retryResp))
            if (verified.isNotBlank()) return TranslateResult(verified, elapsed + retryElapsed, verifiedStateless = true)
        } catch (e: TranslateException) {
            if (cancelHandle?.cancelled == true) throw e
        }
        return TranslateResult(translated, elapsed, verificationFailed = true)
    }

    fun translateBatch(
        config: AiTranslateConfig.EffectiveConfig,
        items: List<String>,
        cancelHandle: CancelHandle? = null
    ): Map<Int, String> {
        if (items.isEmpty()) return emptyMap()
        if (items.size == 1) {
            val res = translate(config, items[0], emptyList(), cancelHandle, compact = true)
            return mapOf(0 to res.translatedText)
        }
        val baseBody = buildBatchRequestBody(config, items)
        val (body, _) = executeChatWithFallback(config, baseBody, cancelHandle)
        val raw = extractTranslatedText(body)
        val parsed = parseBatchTranslatedText(
            raw,
            items.size,
            allowPlainLineFallback = items.none { it.contains('\n') }
        )
        return sanitizeBatchTranslations(items, parsed)
    }

    private fun executeChatRequest(
        config: AiTranslateConfig.EffectiveConfig,
        payloadBytes: ByteArray,
        cancelHandle: CancelHandle?
    ): Pair<String, Long> {
        if (!config.isEndpointConfigured()) {
            throw TranslateException(0, "请先填写 API 地址与模型名称")
        }
        if (!config.isReadyToTranslate()) {
            throw TranslateException(0, "请先填写 API Key")
        }
        val endpoint = resolveCompletionsEndpoint(config.apiBaseUrl)

        val startMs = System.nanoTime() / 1_000_000L
        val timeoutMs = config.timeoutSeconds * 1000
        val conn = (URL(endpoint).openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = minOf(timeoutMs, 8_000)
            readTimeout = timeoutMs
            doInput = true
            doOutput = true
            useCaches = false
            setFixedLengthStreamingMode(payloadBytes.size)
            setRequestProperty("Content-Type", "application/json; charset=utf-8")
            setRequestProperty("Accept", "application/json")
            setRequestProperty("Connection", "keep-alive")
            if (config.apiKey.isNotBlank()) {
                setRequestProperty("Authorization", "Bearer ${config.apiKey}")
            }
        }
        cancelHandle?.attach(conn)
        var keepAliveReusable = false
        try {
            if (cancelHandle?.cancelled == true) {
                throw TranslateException(0, "已取消")
            }
            conn.outputStream.use { out ->
                out.write(payloadBytes)
                out.flush()
            }
            val code = conn.responseCode
            val stream = if (code in 200..299) conn.inputStream else conn.errorStream
            val body = stream?.use { readBoundedUtf8(it) }.orEmpty()
            // Draining and closing the response stream returns the socket to HTTP keep-alive pool.
            keepAliveReusable = (code in 200..299 && body.length < MAX_RESPONSE_BYTES)
            if (code !in 200..299) {
                val detail = extractApiErrorMessageFromBody(body)
                throw TranslateException(code, formatHttpError(code, detail))
            }
            val elapsed = maxOf(1L, (System.nanoTime() / 1_000_000L) - startMs)
            return body to elapsed
        } catch (e: TranslateException) {
            throw e
        } catch (e: SocketTimeoutException) {
            throw TranslateException(0, "请求超时（${config.timeoutSeconds}s）", e)
        } catch (e: Throwable) {
            if (cancelHandle?.cancelled == true) {
                throw TranslateException(0, "已取消", e)
            }
            throw TranslateException(0, "网络请求失败：${e.message ?: e.javaClass.simpleName}", e)
        } finally {
            cancelHandle?.detach(conn)
            if (!keepAliveReusable) {
                try {
                    conn.disconnect()
                } catch (_: Throwable) {
                }
            }
        }
    }

    private fun executeStreamingChatRequest(
        config: AiTranslateConfig.EffectiveConfig,
        payloadBytes: ByteArray,
        cancelHandle: CancelHandle?,
        onPartial: (String) -> Unit
    ): Pair<String, Long> {
        if (!config.isEndpointConfigured()) {
            throw TranslateException(0, "请先填写 API 地址与模型名称")
        }
        if (!config.isReadyToTranslate()) {
            throw TranslateException(0, "请先填写 API Key")
        }
        val endpoint = resolveCompletionsEndpoint(config.apiBaseUrl)

        val startMs = System.nanoTime() / 1_000_000L
        val timeoutMs = config.timeoutSeconds * 1000
        val conn = (URL(endpoint).openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = minOf(timeoutMs, 8_000)
            readTimeout = timeoutMs
            doInput = true
            doOutput = true
            useCaches = false
            setFixedLengthStreamingMode(payloadBytes.size)
            setRequestProperty("Content-Type", "application/json; charset=utf-8")
            setRequestProperty("Accept", "text/event-stream, application/json")
            setRequestProperty("Cache-Control", "no-cache")
            setRequestProperty("Connection", "keep-alive")
            if (config.apiKey.isNotBlank()) {
                setRequestProperty("Authorization", "Bearer ${config.apiKey}")
            }
        }
        cancelHandle?.attach(conn)
        var keepAliveReusable = false
        try {
            if (cancelHandle?.cancelled == true) {
                throw TranslateException(0, "已取消")
            }
            conn.outputStream.use { out ->
                out.write(payloadBytes)
                out.flush()
            }
            val code = conn.responseCode
            if (code !in 200..299) {
                val errBody = conn.errorStream?.use { readBoundedUtf8(it) }.orEmpty()
                val detail = extractApiErrorMessageFromBody(errBody)
                throw TranslateException(code, formatHttpError(code, detail))
            }
            val stream = conn.inputStream
            var streamCloseFailed = false
            val (cleaned, cleanCompletion) = try {
                parseSseStream(
                    input = stream,
                    contentType = conn.contentType,
                    cancelHandle = cancelHandle,
                    onPartial = onPartial
                )
            } finally {
                try {
                    stream.close()
                } catch (_: Throwable) {
                    streamCloseFailed = true
                }
            }
            keepAliveReusable = cleanCompletion && !streamCloseFailed
            val elapsed = maxOf(1L, (System.nanoTime() / 1_000_000L) - startMs)
            return cleaned to elapsed
        } catch (e: TranslateException) {
            throw e
        } catch (e: SocketTimeoutException) {
            throw TranslateException(0, "请求超时（${config.timeoutSeconds}s）", e)
        } catch (e: Throwable) {
            if (cancelHandle?.cancelled == true) {
                throw TranslateException(0, "已取消", e)
            }
            throw TranslateException(0, "网络请求失败：${e.message ?: e.javaClass.simpleName}", e)
        } finally {
            cancelHandle?.detach(conn)
            if (!keepAliveReusable) {
                try {
                    conn.disconnect()
                } catch (_: Throwable) {
                }
            }
        }
    }

    fun testConnection(
        config: AiTranslateConfig.EffectiveConfig,
        cancelHandle: CancelHandle? = null
    ): TranslateResult {
        val sample = if (config.targetLanguage.contains("English", ignoreCase = true)) {
            "こんにちは、世界。"
        } else if (config.targetLanguage.contains("日本")) {
            "Hello, world."
        } else {
            "こんにちは、今日はいい天気ですね。"
        }
        return translate(config, sample, emptyList(), cancelHandle)
    }

    private fun readBoundedUtf8(input: java.io.InputStream): String {
        val reader = BufferedReader(InputStreamReader(input, Charsets.UTF_8))
        val sb = StringBuilder()
        val buf = CharArray(4096)
        var total = 0
        while (true) {
            val n = reader.read(buf)
            if (n < 0) break
            val allowed = minOf(n, MAX_RESPONSE_BYTES - total)
            if (allowed > 0) {
                sb.append(buf, 0, allowed)
                total += allowed
            }
            if (total >= MAX_RESPONSE_BYTES) break
        }
        return sb.toString()
    }

    private fun formatHttpError(code: Int, detail: String?): String {
        val base = when (code) {
            401, 403 -> "认证失败（HTTP $code），请检查 API Key"
            404 -> "接口或模型不存在（HTTP 404），请检查 Base URL 与模型名"
            429 -> "请求过于频繁或额度不足（HTTP 429）"
            in 500..599 -> "服务端错误（HTTP $code）"
            else -> "请求失败（HTTP $code）"
        }
        val shortDetail = detail?.take(140)?.trim().orEmpty()
        return if (shortDetail.isNotEmpty()) "$base：$shortDetail" else base
    }
}
