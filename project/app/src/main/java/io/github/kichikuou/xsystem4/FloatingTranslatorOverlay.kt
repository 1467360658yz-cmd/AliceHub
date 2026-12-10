package io.github.kichikuou.xsystem4

import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Handler
import android.os.Looper
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.ArrayDeque
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * Pure text normalization & utterance filtering helpers for live captured dialogue.
 */
internal object AiTranslateTextPipeline {
    private const val MAX_SOURCE_CHARS = 1800

    fun normalizeCapturedText(raw: String): String {
        val unified = raw.replace("\r\n", "\n").replace('\r', '\n')
        val lines = unified.lines()
            .map { it.trimEnd() }
            .dropWhile { it.isBlank() }
            .dropLastWhile { it.isBlank() }
        val joined = lines.joinToString("\n").trim()
        return if (joined.length > MAX_SOURCE_CHARS) joined.substring(0, MAX_SOURCE_CHARS) else joined
    }

    /**
     * Filters out pure punctuation, control glyphs, and numeric counters so we don't
     * waste API calls on dialogue prompts like "▼" or "……" or "123".
     */
    fun isMeaningfulText(text: String): Boolean {
        val cleaned = normalizeCapturedText(text)
        if (cleaned.isEmpty()) return false
        var hasWordChar = false
        for (ch in cleaned) {
            val type = Character.getType(ch)
            val isLetter = Character.isLetter(ch) ||
                type == Character.OTHER_LETTER.toInt() ||
                (ch in '\u3040'..'\u30FF') || // Hiragana & Katakana
                (ch in '\u4E00'..'\u9FFF') || // CJK Unified Ideographs
                (ch in '\uAC00'..'\uD7AF')    // Hangul
            if (isLetter) {
                hasWordChar = true
                break
            }
        }
        return hasWordChar
    }
}

/**
 * In-game AI translator controller supporting two mutually exclusive modes across
 * System 1-3, System 3.x, and System 4.x:
 * - [AiTranslateConfig.MODE_OVERLAY]: polls native text capture and displays results in
 *   a draggable subtitle bar (toggled on/off from the game modifier menu).
 * - [AiTranslateConfig.MODE_INJECT]: intercepts dialogue synchronously on `SDLThread`
 *   via [AiTranslateBridge.InjectTranslator] with HTTP keep-alive, menu batching, and
 *   background lookahead prefetching, showing no extra floating translator widget.
 */
internal class FloatingTranslatorOverlay(
    private val activity: XSystem4Activity
) : AiTranslateBridge.InjectTranslator {
    companion object {
        private const val POLL_INTERVAL_MS = 120L
        private const val LINE_DEBOUNCE_MS = 160L
        private const val MAX_BATCHED_LINES = 6
        private const val MAX_BATCHED_CHARS = 600
        private const val MAX_PREFETCH_BATCH_ITEMS = 12
        private const val CACHE_FLUSH_DEBOUNCE_MS = 5_000L
    }

    private class PendingSlot {
        private val latch = CountDownLatch(1)
        @Volatile
        var result: String? = null
            private set

        fun complete(value: String?) {
            result = value
            latch.countDown()
        }

        fun await(timeoutMs: Long): String? {
            return try {
                if (latch.await(timeoutMs, TimeUnit.MILLISECONDS)) result else null
            } catch (_: InterruptedException) {
                Thread.currentThread().interrupt()
                null
            }
        }
    }

    private val handler = Handler(Looper.getMainLooper())
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val contextLock = Any()
    private val inFlightLock = Any()

    private var rootContainer: FrameLayout? = null
    private var subtitleCard: LinearLayout? = null
    private var statusDot: View? = null
    private var statusLabel: TextView? = null
    private var btnToggleOriginal: TextView? = null
    private var btnToggleTransparent: TextView? = null
    private var btnRetry: TextView? = null
    private var btnPause: TextView? = null
    private var originalTextView: TextView? = null
    private var translatedTextView: TextView? = null

    @Volatile
    private var config: AiTranslateConfig.EffectiveConfig =
        AiTranslateConfig.GlobalConfig().effectiveForGame(null)
    @Volatile
    private var cache: AiTranslateCache? = null
    private var cacheGameKey: String? = null
    @Volatile
    private var isResumed = true
    @Volatile
    private var isPausedByUser = false
    @Volatile
    private var isDestroyed = false
    @Volatile
    private var cacheFlushScheduled = false

    private var lastCapturedSeq = 0L
    private val pendingLines = ArrayList<String>()
    private var lastTranslatedSource: String? = null
    private var currentSourceText: String? = null
    private var activeJob: Job? = null
    @Volatile
    private var activeCancelHandle: OpenAiTranslateClient.CancelHandle? = null
    @Volatile
    private var activeInjectCancelHandle: OpenAiTranslateClient.CancelHandle? = null
    @Volatile
    private var activePrefetchCancelHandle: OpenAiTranslateClient.CancelHandle? = null

    private val recentContext = ArrayDeque<Pair<String, String>>()
    private val inFlightSlots = HashMap<String, PendingSlot>()

    private val pollRunnable = object : Runnable {
        override fun run() {
            if (isDestroyed || !isResumed || !config.enabled || config.isInjectMode || isPausedByUser) return
            pollOnce()
            handler.postDelayed(this, POLL_INTERVAL_MS)
        }
    }

    private val flushLinesRunnable = Runnable {
        flushPendingLines()
    }

    private val flushCacheRunnable = Runnable {
        cacheFlushScheduled = false
        flushCacheAsync()
    }

    fun attach(initiallyResumed: Boolean = true) {
        if (isDestroyed || rootContainer != null) return
        isResumed = initiallyResumed
        val container = FrameLayout(activity).apply {
            layoutParams = FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
            isClickable = false
            isFocusable = false
            visibility = View.GONE
        }

        val card = buildSubtitleCard()
        container.addView(card)

        rootContainer = container
        subtitleCard = card

        activity.addContentView(
            container,
            FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        )
        container.addOnLayoutChangeListener { _, _, _, _, _, _, _, _, _ ->
            clampViewsIntoParent()
        }
        reloadConfigAndSync()
    }

    fun reloadConfigAndSync() {
        if (isDestroyed) return
        val gameKey = activity.currentAiTranslateGameKey()
        val next = AiTranslateConfig.load(activity).effectiveForGame(gameKey)
        val prevEnabled = config.enabled
        config = next

        if (!next.enabled) {
            stopPolling()
            cancelInFlight()
            AiTranslateBridge.setCaptureEnabled(false)
            AiTranslateBridge.setInjectEnabled(false)
            AiTranslateBridge.setInjectTranslator(null)
            rootContainer?.visibility = View.GONE
            if (prevEnabled) {
                flushCacheNowAsync()
            }
            return
        }

        if (cache == null || cacheGameKey != next.gameKey) {
            flushCacheNowAsync()
            cache = if (next.gameKey.isNotEmpty()) AiTranslateCache.open(activity, next.gameKey) else null
            cacheGameKey = next.gameKey
        }

        val activeNow = isResumed && !isPausedByUser
        if (next.isInjectMode) {
            // Pure in-game injection: no floating translator window or pill on screen;
            // on/off toggle lives inside the game modifier menu.
            stopPolling()
            cancelOverlayInFlight()
            AiTranslateBridge.setCaptureEnabled(false)
            AiTranslateBridge.setInjectTranslator(if (activeNow) this else null)
            AiTranslateBridge.setInjectEnabled(activeNow)

            subtitleCard?.visibility = View.GONE
            rootContainer?.visibility = View.GONE
            return
        }

        // Subtitle bar mode (toggled on/off from the game modifier menu).
        AiTranslateBridge.setInjectEnabled(false)
        AiTranslateBridge.setInjectTranslator(null)
        cancelInjectInFlight()

        applyVisualStyle()
        rootContainer?.visibility = View.VISIBLE
        subtitleCard?.visibility = View.VISIBLE
        positionCardFromConfig()

        if (!next.isReadyToTranslate()) {
            setStatus(0xFFE86A5A.toInt(), activity.getString(R.string.ai_translate_status_unconfigured))
            translatedTextView?.text = activity.getString(R.string.ai_translate_overlay_need_setup)
            originalTextView?.visibility = View.GONE
        } else if (currentSourceText == null) {
            setStatus(0xFF4CD964.toInt(), activity.getString(R.string.ai_translate_status_ready))
            translatedTextView?.text = activity.getString(R.string.ai_translate_overlay_waiting)
            originalTextView?.visibility = View.GONE
        }

        AiTranslateBridge.setCaptureEnabled(activeNow)
        if (activeNow) {
            startPolling()
        } else {
            stopPolling()
        }
    }

    fun onActivityResume() {
        isResumed = true
        reloadConfigAndSync()
    }

    fun onActivityPause() {
        isResumed = false
        stopPolling()
        cancelInFlight()
        AiTranslateBridge.setCaptureEnabled(false)
        AiTranslateBridge.setInjectEnabled(false)
        AiTranslateBridge.setInjectTranslator(null)
        flushCacheNowAsync()
    }

    fun destroy() {
        if (isDestroyed) return
        isDestroyed = true
        stopPolling()
        cancelInFlight()
        handler.removeCallbacks(flushCacheRunnable)
        cacheFlushScheduled = false
        AiTranslateBridge.setCaptureEnabled(false)
        AiTranslateBridge.setInjectEnabled(false)
        AiTranslateBridge.setInjectTranslator(null)
        val c = cache
        cache = null
        if (c != null) {
            Thread { c.flushToDisk() }.start()
        }
        scope.cancel()
        rootContainer?.let { v ->
            (v.parent as? ViewGroup)?.removeView(v)
        }
        rootContainer = null
    }

    /**
     * Synchronous callback invoked on native `SDLThread` in [AiTranslateConfig.MODE_INJECT].
     * Reuses prefetched/in-flight translations whenever available so repeated clicks stay fast.
     */
    override fun translateForInject(sourceUtf8: String, cacheOnly: Boolean): String? {
        if (isDestroyed || !isResumed || isPausedByUser) return null
        val cfg = config
        if (!cfg.enabled || !cfg.isInjectMode) return null

        val source = AiTranslateTextPipeline.normalizeCapturedText(sourceUtf8)
        if (!AiTranslateTextPipeline.isMeaningfulText(source)) return null

        val cached = cache?.get(source, cfg.targetLanguage, cfg.glossary)
        if (!cached.isNullOrEmpty()) {
            recordContext(source, cached)
            return cached
        }

        if (cacheOnly) return null
        if (!cfg.isReadyToTranslate()) return null

        val key = AiTranslateCache.buildKey(source, cfg.targetLanguage, cfg.glossary)
        val existingSlot: PendingSlot?
        val ownedSlot: PendingSlot?
        synchronized(inFlightLock) {
            val existing = inFlightSlots[key]
            if (existing != null) {
                existingSlot = existing
                ownedSlot = null
            } else {
                val created = PendingSlot()
                inFlightSlots[key] = created
                existingSlot = null
                ownedSlot = created
            }
        }

        if (existingSlot != null) {
            val waitMs = (cfg.timeoutSeconds * 1000L).coerceAtMost(15_000L)
            val joined = existingSlot.await(waitMs)
            if (!joined.isNullOrEmpty()) {
                recordContext(source, joined)
                return joined
            }
            // Prefetch may have skipped or failed this item; re-check cache once before giving up.
            return cache?.get(source, cfg.targetLanguage, cfg.glossary)
        }

        val cancelHandle = OpenAiTranslateClient.CancelHandle()
        activeInjectCancelHandle?.cancel()
        activeInjectCancelHandle = cancelHandle
        val contextSnapshot = synchronized(contextLock) { recentContext.toList() }

        var translatedOut: String? = null
        return try {
            val res = OpenAiTranslateClient.translate(
                config = cfg,
                sourceText = source,
                recentHistory = contextSnapshot,
                cancelHandle = cancelHandle,
                compact = true
            )
            if (isDestroyed || cancelHandle.cancelled) return null
            translatedOut = res.translatedText
            cache?.put(source, cfg.targetLanguage, cfg.glossary, res.translatedText)
            scheduleCacheFlush()
            recordContext(source, res.translatedText)
            res.translatedText
        } catch (_: Throwable) {
            null
        } finally {
            if (activeInjectCancelHandle === cancelHandle) {
                activeInjectCancelHandle = null
            }
            synchronized(inFlightLock) {
                if (inFlightSlots[key] === ownedSlot) {
                    inFlightSlots.remove(key)
                }
            }
            ownedSlot?.complete(translatedOut)
        }
    }

    /**
     * Translates a batch of menu strings (`blocking = true`) or prefetches upcoming lines
     * (`blocking = false`) in a single API request and stores results in the shared cache.
     */
    override fun prefetchBatchForInject(sourcesUtf8: List<String>, blocking: Boolean) {
        if (isDestroyed || !isResumed || isPausedByUser) return
        val cfg = config
        if (!cfg.enabled || !cfg.isInjectMode || !cfg.isReadyToTranslate()) return

        val pendingItems = ArrayList<Triple<String, String, PendingSlot>>()
        val seenKeys = HashSet<String>()
        synchronized(inFlightLock) {
            for (raw in sourcesUtf8) {
                if (pendingItems.size >= MAX_PREFETCH_BATCH_ITEMS) break
                val source = AiTranslateTextPipeline.normalizeCapturedText(raw)
                if (!AiTranslateTextPipeline.isMeaningfulText(source)) continue
                val key = AiTranslateCache.buildKey(source, cfg.targetLanguage, cfg.glossary)
                if (!seenKeys.add(key)) continue
                if (!cache?.get(source, cfg.targetLanguage, cfg.glossary).isNullOrEmpty()) continue
                if (inFlightSlots.containsKey(key)) continue
                val slot = PendingSlot()
                inFlightSlots[key] = slot
                pendingItems.add(Triple(source, key, slot))
            }
        }
        if (pendingItems.isEmpty()) return

        val work = {
            val cancelHandle = OpenAiTranslateClient.CancelHandle()
            if (blocking) {
                activeInjectCancelHandle?.cancel()
                activeInjectCancelHandle = cancelHandle
            } else {
                activePrefetchCancelHandle = cancelHandle
            }
            val resolvedMap = HashMap<String, String>()
            try {
                if (!isDestroyed && isResumed && !isPausedByUser) {
                    val texts = pendingItems.map { it.first }
                    val translated = OpenAiTranslateClient.translateBatch(cfg, texts, cancelHandle)
                    if (!isDestroyed && !cancelHandle.cancelled && translated.isNotEmpty()) {
                        var storedAny = false
                        for ((idx, tr) in translated) {
                            val item = pendingItems.getOrNull(idx) ?: continue
                            if (tr.isNotBlank()) {
                                cache?.put(item.first, cfg.targetLanguage, cfg.glossary, tr)
                                resolvedMap[item.second] = tr
                                storedAny = true
                            }
                        }
                        if (storedAny) {
                            scheduleCacheFlush()
                        }
                    }
                }
            } catch (_: Throwable) {
            } finally {
                if (blocking && activeInjectCancelHandle === cancelHandle) {
                    activeInjectCancelHandle = null
                } else if (!blocking && activePrefetchCancelHandle === cancelHandle) {
                    activePrefetchCancelHandle = null
                }
                synchronized(inFlightLock) {
                    for ((_, key, slot) in pendingItems) {
                        if (inFlightSlots[key] === slot) {
                            inFlightSlots.remove(key)
                        }
                    }
                }
                for ((_, key, slot) in pendingItems) {
                    slot.complete(resolvedMap[key])
                }
            }
        }

        if (blocking) {
            work()
        } else {
            scope.launch(Dispatchers.IO) {
                work()
            }
        }
    }

    private fun startPolling() {
        handler.removeCallbacks(pollRunnable)
        handler.postDelayed(pollRunnable, POLL_INTERVAL_MS)
    }

    private fun stopPolling() {
        handler.removeCallbacks(pollRunnable)
        handler.removeCallbacks(flushLinesRunnable)
        pendingLines.clear()
    }

    private fun cancelOverlayInFlight() {
        activeCancelHandle?.cancel()
        activeCancelHandle = null
        activeJob?.cancel()
        activeJob = null
    }

    private fun cancelInjectInFlight() {
        activeInjectCancelHandle?.cancel()
        activeInjectCancelHandle = null
        activePrefetchCancelHandle?.cancel()
        activePrefetchCancelHandle = null
        val stale: List<PendingSlot>
        synchronized(inFlightLock) {
            stale = inFlightSlots.values.toList()
            inFlightSlots.clear()
        }
        for (slot in stale) {
            slot.complete(null)
        }
    }

    private fun cancelInFlight() {
        cancelOverlayInFlight()
        cancelInjectInFlight()
    }

    private fun pollOnce() {
        val batch = AiTranslateBridge.pollCapturedText(lastCapturedSeq) ?: return
        if (batch.latestSeq > lastCapturedSeq) {
            lastCapturedSeq = batch.latestSeq
        }
        if (batch.chunks.isEmpty()) return

        for (chunk in batch.chunks) {
            if (chunk.kind == AiTranslateBridge.KIND_FLUSH) {
                if (pendingLines.isNotEmpty()) {
                    handler.removeCallbacks(flushLinesRunnable)
                    flushPendingLines()
                }
                handleUtterance(chunk.text, forceRefresh = false)
            } else {
                val clean = AiTranslateTextPipeline.normalizeCapturedText(chunk.text)
                if (clean.isNotEmpty() && pendingLines.lastOrNull() != clean) {
                    pendingLines.add(clean)
                }
                handler.removeCallbacks(flushLinesRunnable)
                val totalChars = pendingLines.sumOf { it.length }
                if (pendingLines.size >= MAX_BATCHED_LINES || totalChars >= MAX_BATCHED_CHARS) {
                    flushPendingLines()
                } else {
                    handler.postDelayed(flushLinesRunnable, LINE_DEBOUNCE_MS)
                }
            }
        }
    }

    private fun flushPendingLines() {
        if (pendingLines.isEmpty()) return
        val combined = pendingLines.joinToString("\n")
        pendingLines.clear()
        handleUtterance(combined, forceRefresh = false)
    }

    private fun handleUtterance(rawText: String, forceRefresh: Boolean) {
        val source = AiTranslateTextPipeline.normalizeCapturedText(rawText)
        if (!AiTranslateTextPipeline.isMeaningfulText(source)) return
        if (!forceRefresh && source == lastTranslatedSource) return

        currentSourceText = source
        lastTranslatedSource = source
        renderOriginalText(source)

        val cfg = config
        if (!cfg.isReadyToTranslate()) {
            setStatus(0xFFE86A5A.toInt(), activity.getString(R.string.ai_translate_status_unconfigured))
            translatedTextView?.text = activity.getString(R.string.ai_translate_overlay_need_setup)
            return
        }

        if (!forceRefresh) {
            val cached = cache?.get(source, cfg.targetLanguage, cfg.glossary)
            if (!cached.isNullOrEmpty()) {
                cancelOverlayInFlight()
                setStatus(0xFF4CD964.toInt(), activity.getString(R.string.ai_translate_status_cached))
                translatedTextView?.text = cached
                recordContext(source, cached)
                return
            }
        }

        cancelOverlayInFlight()
        val cancelHandle = OpenAiTranslateClient.CancelHandle()
        activeCancelHandle = cancelHandle
        setStatus(0xFFFFB74D.toInt(), activity.getString(R.string.ai_translate_status_translating))
        val contextSnapshot = synchronized(contextLock) { recentContext.toList() }

        activeJob = scope.launch {
            val outcome = withContext(Dispatchers.IO) {
                try {
                    Result.success(
                        OpenAiTranslateClient.translate(
                            config = cfg,
                            sourceText = source,
                            recentHistory = contextSnapshot,
                            cancelHandle = cancelHandle
                        )
                    )
                } catch (e: Throwable) {
                    Result.failure(e)
                }
            }
            if (isDestroyed || cancelHandle.cancelled || currentSourceText != source) return@launch
            activeCancelHandle = null
            activeJob = null
            outcome.onSuccess { res ->
                cache?.put(source, cfg.targetLanguage, cfg.glossary, res.translatedText)
                scheduleCacheFlush()
                setStatus(0xFF4CD964.toInt(), activity.getString(R.string.ai_translate_status_done_ms, res.latencyMs))
                translatedTextView?.text = res.translatedText
                recordContext(source, res.translatedText)
            }.onFailure { err ->
                setStatus(0xFFE86A5A.toInt(), activity.getString(R.string.ai_translate_status_error))
                translatedTextView?.text = err.message ?: activity.getString(R.string.ai_translate_status_error)
            }
        }
    }

    private fun recordContext(source: String, translated: String) {
        synchronized(contextLock) {
            if (recentContext.peekLast()?.first != source) {
                recentContext.addLast(source to translated)
                while (recentContext.size > AiTranslateConfig.MAX_CONTEXT_TURNS) {
                    recentContext.removeFirst()
                }
            }
        }
    }

    private fun scheduleCacheFlush() {
        if (isDestroyed || cacheFlushScheduled) return
        cacheFlushScheduled = true
        handler.postDelayed(flushCacheRunnable, CACHE_FLUSH_DEBOUNCE_MS)
    }

    private fun flushCacheNowAsync() {
        handler.removeCallbacks(flushCacheRunnable)
        cacheFlushScheduled = false
        flushCacheAsync()
    }

    private fun flushCacheAsync() {
        val c = cache ?: return
        scope.launch(Dispatchers.IO) {
            c.flushToDisk()
        }
    }

    private fun renderOriginalText(source: String?) {
        val tv = originalTextView ?: return
        if (!config.showOriginalText || source.isNullOrBlank()) {
            tv.visibility = View.GONE
            return
        }
        tv.text = source
        tv.visibility = View.VISIBLE
    }

    private fun setStatus(dotColor: Int, label: String) {
        statusDot?.background = GradientDrawable().apply {
            shape = GradientDrawable.OVAL
            setColor(dotColor)
        }
        statusLabel?.text = label
    }

    private fun applyVisualStyle() {
        val card = subtitleCard ?: return
        val transparent = config.overlayTransparent
        if (transparent) {
            card.background = null
            card.elevation = 0f
        } else {
            val alphaByte = ((config.overlayAlphaPercent / 100f) * 255f).roundToInt().coerceIn(80, 255)
            val bgColor = (alphaByte shl 24) or 0x10141B
            card.background = GradientDrawable().apply {
                cornerRadius = dp(14).toFloat()
                setColor(bgColor)
                setStroke(dp(1), 0x44FFFFFF)
            }
            card.elevation = dp(6).toFloat()
        }
        val sp = config.overlayFontSizeSp.toFloat()
        translatedTextView?.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp)
        originalTextView?.setTextSize(TypedValue.COMPLEX_UNIT_SP, (sp - 3f).coerceAtLeast(10f))

        val shadowRadius = if (transparent) dp(2).toFloat().coerceAtLeast(3f) else 0f
        val shadowDy = if (transparent) dp(1).toFloat().coerceAtLeast(1f) else 0f
        val shadowColor = if (transparent) 0xF0000000.toInt() else Color.TRANSPARENT
        translatedTextView?.setShadowLayer(shadowRadius, 0f, shadowDy, shadowColor)
        originalTextView?.setShadowLayer(shadowRadius, 0f, shadowDy, shadowColor)
        statusLabel?.setShadowLayer(shadowRadius, 0f, shadowDy, shadowColor)

        renderOriginalText(currentSourceText)
        updateControlButtonStyles()
    }

    private fun updateControlButtonStyles() {
        val transparent = config.overlayTransparent
        val pillBgColor = if (transparent) 0x66000000 else 0x28FFFFFF
        val pillStrokeColor = if (transparent) 0x33FFFFFF else Color.TRANSPARENT
        listOfNotNull(btnToggleOriginal, btnToggleTransparent, btnRetry, btnPause).forEach { btn ->
            btn.background = GradientDrawable().apply {
                cornerRadius = dp(8).toFloat()
                setColor(pillBgColor)
                if (pillStrokeColor != Color.TRANSPARENT) {
                    setStroke(dp(1).coerceAtLeast(1), pillStrokeColor)
                }
            }
        }
        btnToggleOriginal?.alpha = if (config.showOriginalText) 1.0f else 0.50f
        btnToggleTransparent?.alpha = if (transparent) 1.0f else 0.50f
        btnRetry?.alpha = 0.92f
        btnPause?.alpha = if (isPausedByUser) 1.0f else 0.92f
        btnPause?.text = activity.getString(
            if (isPausedByUser) R.string.ai_translate_btn_resume_short
            else R.string.ai_translate_btn_pause_short
        )
    }

    private fun buildSubtitleCard(): LinearLayout {
        val card = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(12), dp(8), dp(12), dp(10))
            elevation = dp(6).toFloat()
        }

        val headerRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }

        val dot = View(activity).apply {
            layoutParams = LinearLayout.LayoutParams(dp(7), dp(7)).apply {
                marginEnd = dp(6)
            }
        }
        statusDot = dot

        val statusTv = TextView(activity).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
            setTextColor(0xEECFD8E3.toInt())
            typeface = Typeface.DEFAULT_BOLD
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        }
        statusLabel = statusTv

        val origBtn = makeTinyActionButton(activity.getString(R.string.ai_translate_btn_orig_short)) {
            val nextShow = !config.showOriginalText
            val updated = AiTranslateConfig.updateShowOriginalText(activity, nextShow)
            config = updated.effectiveForGame(config.gameKey)
            applyVisualStyle()
        }
        btnToggleOriginal = origBtn

        val transparentBtn = makeTinyActionButton(activity.getString(R.string.ai_translate_btn_transparent_short)) {
            val nextTransparent = !config.overlayTransparent
            val updated = AiTranslateConfig.updateOverlayTransparent(activity, nextTransparent)
            config = updated.effectiveForGame(config.gameKey)
            applyVisualStyle()
        }
        btnToggleTransparent = transparentBtn

        val retryBtn = makeTinyActionButton(activity.getString(R.string.ai_translate_btn_retry_short)) {
            val src = currentSourceText
            if (!src.isNullOrBlank()) {
                handleUtterance(src, forceRefresh = true)
            }
        }
        btnRetry = retryBtn

        val pauseBtn = makeTinyActionButton(activity.getString(R.string.ai_translate_btn_pause_short)) {
            togglePause()
        }
        btnPause = pauseBtn

        headerRow.addView(dot)
        headerRow.addView(statusTv)
        headerRow.addView(origBtn)
        headerRow.addView(transparentBtn)
        headerRow.addView(retryBtn)
        headerRow.addView(pauseBtn)

        val origTv = TextView(activity).apply {
            setTextColor(0xFFD5DFEC.toInt())
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            maxLines = 3
            ellipsize = TextUtils.TruncateAt.END
            setLineSpacing(0f, 1.15f)
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(4)
            }
        }
        originalTextView = origTv

        val scroll = ScrollView(activity).apply {
            isVerticalScrollBarEnabled = false
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(4)
            }
        }
        val transTv = TextView(activity).apply {
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, config.overlayFontSizeSp.toFloat())
            setLineSpacing(0f, 1.22f)
            maxLines = 5
            ellipsize = TextUtils.TruncateAt.END
        }
        translatedTextView = transTv
        scroll.addView(transTv)

        card.addView(headerRow)
        card.addView(origTv)
        card.addView(scroll)

        val screenW = activity.resources.displayMetrics.widthPixels
        val cardW = minOf(screenW - dp(28), dp(580)).coerceAtLeast(dp(260))
        card.layoutParams = FrameLayout.LayoutParams(
            cardW,
            ViewGroup.LayoutParams.WRAP_CONTENT,
            Gravity.TOP or Gravity.START
        )

        attachDragListener(card)
        return card
    }

    private fun togglePause() {
        isPausedByUser = !isPausedByUser
        updateControlButtonStyles()
        if (config.isInjectMode) {
            if (isPausedByUser) {
                cancelInjectInFlight()
                AiTranslateBridge.setInjectEnabled(false)
                AiTranslateBridge.setInjectTranslator(null)
            } else {
                AiTranslateBridge.setInjectTranslator(this)
                AiTranslateBridge.setInjectEnabled(true)
            }
            return
        }
        if (isPausedByUser) {
            stopPolling()
            cancelOverlayInFlight()
            AiTranslateBridge.setCaptureEnabled(false)
            setStatus(0xFF9AA4B2.toInt(), activity.getString(R.string.ai_translate_status_paused))
        } else {
            AiTranslateBridge.setCaptureEnabled(true)
            setStatus(0xFF4CD964.toInt(), activity.getString(R.string.ai_translate_status_ready))
            startPolling()
        }
    }

    private fun makeTinyActionButton(label: String, onClick: () -> Unit): TextView {
        return TextView(activity).apply {
            text = label
            setTextColor(0xF2FFFFFF.toInt())
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            includeFontPadding = false
            minWidth = dp(28)
            minHeight = dp(24)
            setPadding(dp(8), dp(4), dp(8), dp(4))
            background = GradientDrawable().apply {
                cornerRadius = dp(8).toFloat()
                setColor(0x28FFFFFF)
            }
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                marginStart = dp(6)
            }
            setOnClickListener { onClick() }
        }
    }

    private fun attachDragListener(target: View) {
        var downRawX = 0f
        var downRawY = 0f
        var startLeft = 0
        var startTop = 0
        var dragging = false

        target.setOnTouchListener { v, event ->
            val parent = rootContainer ?: return@setOnTouchListener false
            val lp = v.layoutParams as FrameLayout.LayoutParams
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downRawX = event.rawX
                    downRawY = event.rawY
                    startLeft = lp.leftMargin
                    startTop = lp.topMargin
                    dragging = false
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    val dx = event.rawX - downRawX
                    val dy = event.rawY - downRawY
                    if (!dragging && (abs(dx) > dp(6) || abs(dy) > dp(6))) {
                        dragging = true
                    }
                    if (dragging) {
                        val maxLeft = (parent.width - v.width).coerceAtLeast(0)
                        val maxTop = (parent.height - v.height).coerceAtLeast(0)
                        lp.leftMargin = (startLeft + dx.roundToInt()).coerceIn(0, maxLeft)
                        lp.topMargin = (startTop + dy.roundToInt()).coerceIn(0, maxTop)
                        v.layoutParams = lp
                    }
                    true
                }
                MotionEvent.ACTION_UP -> {
                    if (dragging) {
                        val maxLeft = (parent.width - v.width).coerceAtLeast(1)
                        val maxTop = (parent.height - v.height).coerceAtLeast(1)
                        val xf = lp.leftMargin.toFloat() / maxLeft.toFloat()
                        val yf = lp.topMargin.toFloat() / maxTop.toFloat()
                        AiTranslateConfig.updateOverlayPosition(activity, xf, yf)
                        config = config.copy(overlayPosXFraction = xf, overlayPosYFraction = yf)
                    }
                    true
                }
                MotionEvent.ACTION_CANCEL -> true
                else -> false
            }
        }
    }

    private fun positionCardFromConfig() {
        val parent = rootContainer ?: return
        val card = subtitleCard ?: return
        parent.post {
            if (isDestroyed) return@post
            val pw = parent.width
            val ph = parent.height
            if (pw <= 0 || ph <= 0) return@post
            val lp = card.layoutParams as FrameLayout.LayoutParams
            val desiredW = minOf(pw - dp(28), dp(580)).coerceAtLeast(dp(240))
            if (lp.width != desiredW) {
                lp.width = desiredW
            }
            val cw = if (card.width > 0) card.width else desiredW
            val ch = if (card.height > 0) card.height else dp(96)
            val maxLeft = (pw - cw).coerceAtLeast(0)
            val maxTop = (ph - ch).coerceAtLeast(0)
            if (config.overlayPosXFraction >= 0f && config.overlayPosYFraction >= 0f) {
                lp.leftMargin = (config.overlayPosXFraction * maxLeft).roundToInt().coerceIn(0, maxLeft)
                lp.topMargin = (config.overlayPosYFraction * maxTop).roundToInt().coerceIn(0, maxTop)
            } else {
                // Default position: top-center so the game's bottom dialogue box remains unobstructed.
                lp.leftMargin = ((pw - cw) / 2).coerceIn(0, maxLeft)
                lp.topMargin = dp(12).coerceIn(0, maxTop)
            }
            card.layoutParams = lp
        }
    }

    private fun clampViewsIntoParent() {
        val parent = rootContainer ?: return
        val v = subtitleCard ?: return
        val pw = parent.width
        val ph = parent.height
        if (pw <= 0 || ph <= 0 || v.width <= 0 || v.height <= 0) return
        val lp = v.layoutParams as FrameLayout.LayoutParams
        val maxLeft = (pw - v.width).coerceAtLeast(0)
        val maxTop = (ph - v.height).coerceAtLeast(0)
        val nl = lp.leftMargin.coerceIn(0, maxLeft)
        val nt = lp.topMargin.coerceIn(0, maxTop)
        if (nl != lp.leftMargin || nt != lp.topMargin) {
            lp.leftMargin = nl
            lp.topMargin = nt
            v.layoutParams = lp
        }
    }

    private fun dp(value: Int): Int =
        (value * activity.resources.displayMetrics.density).roundToInt()
}
