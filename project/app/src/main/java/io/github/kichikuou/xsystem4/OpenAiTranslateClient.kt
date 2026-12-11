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
import java.util.concurrent.atomic.AtomicReference

/**
 * Lightweight OpenAI-compatible Chat Completions client built on [HttpURLConnection].
 *
 * Works with DeepSeek, OpenAI, SiliconFlow, OpenRouter, local Ollama, and any custom
 * OpenAI-compatible proxy without adding third-party HTTP dependencies.
 */
object OpenAiTranslateClient {
    private const val MAX_RESPONSE_BYTES = 512 * 1024
    private val thinkingHintUnsupported = Collections.synchronizedSet(HashSet<String>())

    data class TranslateResult(
        val translatedText: String,
        val latencyMs: Long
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
                sb.append("Translate game text from ").append(sourceLanguage)
                    .append(" to ").append(targetLanguage).append(". ")
            } else {
                sb.append("Translate game text to ").append(targetLanguage).append(". ")
            }
            sb.append("Output ONLY natural translated text without notes, quotes, or markdown. Merge mid-sentence line breaks naturally.")
        } else {
            sb.append("You are an accurate, natural visual novel and RPG dialogue translator.\n")
            if (sourceLanguage.isNotBlank() && sourceLanguage != AiTranslateConfig.SOURCE_AUTO) {
                sb.append("Translate the user's game dialogue from ").append(sourceLanguage)
                    .append(" into ").append(targetLanguage).append(".\n")
            } else {
                sb.append("Translate the user's game dialogue into ").append(targetLanguage).append(".\n")
            }
            sb.append("Rules:\n")
            sb.append("- Output ONLY the translated text. Never add notes, explanations, quotes, or markdown.\n")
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

    @JvmOverloads
    fun buildRequestBody(
        config: AiTranslateConfig.EffectiveConfig,
        sourceText: String,
        recentHistory: List<Pair<String, String>>,
        compact: Boolean = false
    ): JSONObject {
        val messages = JSONArray()
        messages.put(
            JSONObject()
                .put("role", "system")
                .put(
                    "content",
                    buildSystemPrompt(
                        targetLanguage = config.targetLanguage,
                        sourceLanguage = config.sourceLanguage,
                        glossary = config.glossary,
                        customPrompt = config.customPrompt,
                        compact = compact
                    )
                )
        )
        val maxTurns = if (compact) minOf(config.contextTurns, 1) else config.contextTurns
        val historySlice = if (maxTurns > 0) {
            recentHistory.takeLast(maxTurns)
        } else {
            emptyList()
        }
        for ((src, dst) in historySlice) {
            if (src.isNotBlank() && dst.isNotBlank()) {
                messages.put(JSONObject().put("role", "user").put("content", src))
                messages.put(JSONObject().put("role", "assistant").put("content", dst))
            }
        }
        messages.put(JSONObject().put("role", "user").put("content", sourceText))

        val body = JSONObject()
            .put("model", config.model)
            .put("temperature", config.temperature)
            .put("stream", false)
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
            host == "generativelanguage.googleapis.com" &&
                (m.startsWith("gemini-2.5") || m.startsWith("gemini-3")) -> {
                body.put("reasoning_effort", "none")
                true
            }
            host == "dashscope.aliyuncs.com" && m.contains("qwen3") -> {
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

    private fun executeChatWithFallback(
        config: AiTranslateConfig.EffectiveConfig,
        baseBody: JSONObject,
        cancelHandle: CancelHandle?
    ): Pair<String, Long> {
        val hintedBody = JSONObject(baseBody.toString())
        val appliedHint = applyFastThinkingHint(hintedBody, config.apiBaseUrl, config.model)
        if (!appliedHint) {
            return executeChatRequest(config, baseBody.toString().toByteArray(Charsets.UTF_8), cancelHandle)
        }
        return try {
            executeChatRequest(config, hintedBody.toString().toByteArray(Charsets.UTF_8), cancelHandle)
        } catch (e: TranslateException) {
            if ((e.httpCode == 400 || e.httpCode == 422) && cancelHandle?.cancelled != true) {
                markThinkingHintUnsupported(config.apiBaseUrl, config.model)
                executeChatRequest(config, baseBody.toString().toByteArray(Charsets.UTF_8), cancelHandle)
            } else {
                throw e
            }
        }
    }

    fun buildBatchRequestBody(
        config: AiTranslateConfig.EffectiveConfig,
        items: List<String>
    ): JSONObject {
        val sb = StringBuilder()
        if (config.sourceLanguage.isNotBlank() && config.sourceLanguage != AiTranslateConfig.SOURCE_AUTO) {
            sb.append("Translate each numbered game text item from ").append(config.sourceLanguage)
                .append(" into ").append(config.targetLanguage).append(".\n")
        } else {
            sb.append("Translate each numbered game text item into ").append(config.targetLanguage).append(".\n")
        }
        sb.append("Format each item strictly on its own line starting with ASCII [1], [2], ... (never use 【1】 or markdown). Output ONLY the tagged translations without notes.")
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
            .put("stream", false)
            .put("messages", messages)
        return body
    }

    fun parseBatchTranslatedText(rawText: String, expectedCount: Int): Map<Int, String> {
        if (expectedCount <= 0) return emptyMap()
        val cleaned = cleanModelOutput(rawText)
        if (cleaned.isEmpty()) return emptyMap()

        fun extractWithRegex(regex: Regex): Map<Int, String> {
            val matches = regex.findAll(cleaned).toList()
            if (matches.isEmpty()) return emptyMap()
            val out = LinkedHashMap<Int, String>()
            for (i in matches.indices) {
                val idx1 = matches[i].groupValues[1].toIntOrNull() ?: continue
                val zeroIdx = idx1 - 1
                if (zeroIdx !in 0 until expectedCount) continue
                val contentStart = matches[i].range.last + 1
                val contentEnd = if (i + 1 < matches.size) matches[i + 1].range.first else cleaned.length
                if (contentStart <= contentEnd) {
                    val value = cleaned.substring(contentStart, contentEnd).trim()
                    if (value.isNotEmpty()) {
                        out[zeroIdx] = value
                    }
                }
            }
            return out
        }

        // Strategy 1: Bracketed / tagged markers: [1], 【1】, ［1］, (1), （1）, **[1]**, - [1]:
        val bracketTagRegex = Regex(
            "(?m)^[ \\t]*(?:[-*•][ \\t]*)?(?:\\*\\*)?(?:\\[|【|［|\\(|（)(\\d+)(?:\\]|】|］|\\)|）)(?:\\*\\*)?[ \\t]*[:：]?[ \\t]*"
        )
        val bracketParsed = extractWithRegex(bracketTagRegex)
        if (bracketParsed.size >= expectedCount || (bracketParsed.isNotEmpty() && expectedCount == 1)) {
            return bracketParsed
        }

        // Strategy 1b: Inline bracketed markers on a single line: "[1] foo [2] bar" or "【1】foo 【2】bar"
        if (expectedCount > 1) {
            val inlineBracketRegex = Regex(
                "(?:^|\\s)(?:\\*\\*)?(?:\\[|【|［)(\\d+)(?:\\]|】|］)(?:\\*\\*)?[ \\t]*[:：]?[ \\t]*"
            )
            val inlineParsed = extractWithRegex(inlineBracketRegex)
            if (inlineParsed.size > bracketParsed.size) {
                return inlineParsed
            }
        }
        if (bracketParsed.isNotEmpty()) {
            return bracketParsed
        }

        // Strategy 2: Standard numbered list: "1. ", "1、", "1) ", "1: ", "1： "
        val numberedListRegex = Regex(
            "(?m)^[ \\t]*(?:[-*•][ \\t]*)?(?:\\*\\*)?(\\d+)(?:\\.|、|\\)|）|:|：)(?:\\*\\*)?[ \\t]*"
        )
        val numberedParsed = extractWithRegex(numberedListRegex)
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
                val out = LinkedHashMap<Int, String>()
                for (i in 0 until expectedCount) {
                    val v = obj.optString((i + 1).toString(), "").trim()
                        .ifEmpty { obj.optString(i.toString(), "").trim() }
                    if (v.isNotEmpty()) out[i] = v
                }
                if (out.isNotEmpty()) return out
            } catch (_: Throwable) {
            }
        }

        // Strategy 4: Single item or exact non-blank line count match
        if (expectedCount == 1) {
            return mapOf(0 to cleaned)
        }
        val nonBlankLines = cleaned.lines().map { it.trim() }.filter { it.isNotEmpty() }
        if (nonBlankLines.size == expectedCount) {
            val out = LinkedHashMap<Int, String>(expectedCount)
            for (i in 0 until expectedCount) {
                out[i] = nonBlankLines[i]
            }
            return out
        }
        return emptyMap()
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
        text = text.replace(Regex("(?is)<(?:think|thought)>.*?</(?:think|thought)>"), "").trim()
        if (text.startsWith("```") && text.endsWith("```") && text.length >= 6) {
            val firstNl = text.indexOf('\n')
            if (firstNl in 3 until text.length - 3) {
                text = text.substring(firstNl + 1, text.length - 3).trim()
            }
        }
        return text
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
        val baseBody = buildRequestBody(config, sourceText, recentHistory, compact = compact)
        val (body, elapsed) = executeChatWithFallback(config, baseBody, cancelHandle)
        val translated = extractTranslatedText(body)
        return TranslateResult(translated, elapsed)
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
        return parseBatchTranslatedText(raw, items.size)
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
