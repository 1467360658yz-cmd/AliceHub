package io.github.kichikuou.xsystem4

import android.app.AlertDialog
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
import android.view.WindowManager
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
 *   a draggable floating subtitle bar.
 * - [AiTranslateConfig.MODE_INJECT]: intercepts dialogue synchronously on `SDLThread`
 *   via [AiTranslateBridge.InjectTranslator] and injects translated text directly into
 *   the game's own text box, showing only a tiny edge status pill.
 */
internal class FloatingTranslatorOverlay(
    private val activity: XSystem4Activity
) : AiTranslateBridge.InjectTranslator {
    companion object {
        private const val POLL_INTERVAL_MS = 120L
        private const val LINE_DEBOUNCE_MS = 160L
        private const val MAX_BATCHED_LINES = 6
        private const val MAX_BATCHED_CHARS = 600
        private const val MAX_HISTORY_ITEMS = 25
    }

    private data class HistoryItem(
        val source: String,
        val translated: String,
        val fromCache: Boolean
    )

    private val handler = Handler(Looper.getMainLooper())
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val historyLock = Any()

    private var rootContainer: FrameLayout? = null
    private var subtitleCard: LinearLayout? = null
    private var collapsedPill: TextView? = null
    private var statusDot: View? = null
    private var statusLabel: TextView? = null
    private var btnToggleOriginal: TextView? = null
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
    private var isCollapsed = false
    @Volatile
    private var isDestroyed = false

    private var lastCapturedSeq = 0L
    private val pendingLines = ArrayList<String>()
    private var lastTranslatedSource: String? = null
    private var currentSourceText: String? = null
    @Volatile
    private var lastInjectError: String? = null
    private var activeJob: Job? = null
    @Volatile
    private var activeCancelHandle: OpenAiTranslateClient.CancelHandle? = null
    @Volatile
    private var activeInjectCancelHandle: OpenAiTranslateClient.CancelHandle? = null
    private var activeDialog: AlertDialog? = null

    private val history = ArrayDeque<HistoryItem>()
    private val recentContext = ArrayDeque<Pair<String, String>>()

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
        val pill = buildCollapsedPill()
        container.addView(card)
        container.addView(pill)

        rootContainer = container
        subtitleCard = card
        collapsedPill = pill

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
                flushCacheAsync()
            }
            return
        }

        if (cache == null || cacheGameKey != next.gameKey) {
            flushCacheAsync()
            cache = if (next.gameKey.isNotEmpty()) AiTranslateCache.open(activity, next.gameKey) else null
            cacheGameKey = next.gameKey
        }

        applyVisualStyle()
        rootContainer?.visibility = View.VISIBLE

        val activeNow = isResumed && !isPausedByUser
        if (next.isInjectMode) {
            // In-place injection mode: hide the large subtitle bar and keep only a tiny edge pill.
            stopPolling()
            cancelOverlayInFlight()
            AiTranslateBridge.setCaptureEnabled(false)
            AiTranslateBridge.setInjectTranslator(if (activeNow) this else null)
            AiTranslateBridge.setInjectEnabled(activeNow)

            subtitleCard?.visibility = View.GONE
            collapsedPill?.visibility = View.VISIBLE
            updateInjectPillStyle(
                when {
                    isPausedByUser -> PillState.PAUSED
                    !next.isReadyToTranslate() -> PillState.ERROR
                    else -> PillState.READY
                }
            )
            clampViewsIntoParent()
            return
        }

        // Floating subtitle overlay mode.
        AiTranslateBridge.setInjectEnabled(false)
        AiTranslateBridge.setInjectTranslator(null)
        cancelInjectInFlight()

        subtitleCard?.visibility = if (isCollapsed) View.GONE else View.VISIBLE
        collapsedPill?.visibility = if (isCollapsed) View.VISIBLE else View.GONE
        updateOverlayPillStyle()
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
        flushCacheAsync()
    }

    fun destroy() {
        if (isDestroyed) return
        isDestroyed = true
        stopPolling()
        cancelInFlight()
        AiTranslateBridge.setCaptureEnabled(false)
        AiTranslateBridge.setInjectEnabled(false)
        AiTranslateBridge.setInjectTranslator(null)
        dismissActiveDialog()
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
     * Never touches Android UI views directly; posts lightweight pill state updates to main thread.
     */
    override fun translateForInject(sourceUtf8: String, cacheOnly: Boolean): String? {
        if (isDestroyed || !isResumed || isPausedByUser) return null
        val cfg = config
        if (!cfg.enabled || !cfg.isInjectMode) return null

        val source = AiTranslateTextPipeline.normalizeCapturedText(sourceUtf8)
        if (!AiTranslateTextPipeline.isMeaningfulText(source)) return null

        val cached = cache?.get(source, cfg.targetLanguage, cfg.glossary)
        if (!cached.isNullOrEmpty()) {
            recordHistory(source, cached, fromCache = true)
            lastInjectError = null
            handler.post {
                if (!isDestroyed && config.isInjectMode && !isPausedByUser) {
                    updateInjectPillStyle(PillState.READY)
                }
            }
            return cached
        }

        if (cacheOnly) return null
        if (!cfg.isReadyToTranslate()) {
            lastInjectError = activity.getString(R.string.ai_translate_overlay_need_setup)
            handler.post {
                if (!isDestroyed && config.isInjectMode) {
                    updateInjectPillStyle(PillState.ERROR)
                }
            }
            return null
        }

        val cancelHandle = OpenAiTranslateClient.CancelHandle()
        activeInjectCancelHandle?.cancel()
        activeInjectCancelHandle = cancelHandle
        val contextSnapshot = synchronized(historyLock) { recentContext.toList() }

        handler.post {
            if (!isDestroyed && config.isInjectMode && !isPausedByUser) {
                updateInjectPillStyle(PillState.BUSY)
            }
        }

        return try {
            val res = OpenAiTranslateClient.translate(
                config = cfg,
                sourceText = source,
                recentHistory = contextSnapshot,
                cancelHandle = cancelHandle
            )
            if (isDestroyed || cancelHandle.cancelled) return null
            cache?.put(source, cfg.targetLanguage, cfg.glossary, res.translatedText)
            flushCacheAsync()
            recordHistory(source, res.translatedText, fromCache = false)
            lastInjectError = null
            handler.post {
                if (!isDestroyed && config.isInjectMode && !isPausedByUser) {
                    updateInjectPillStyle(PillState.READY)
                }
            }
            res.translatedText
        } catch (e: Throwable) {
            if (!cancelHandle.cancelled) {
                lastInjectError = e.message ?: activity.getString(R.string.ai_translate_status_error)
                handler.post {
                    if (!isDestroyed && config.isInjectMode) {
                        updateInjectPillStyle(PillState.ERROR)
                    }
                }
            }
            null
        } finally {
            if (activeInjectCancelHandle === cancelHandle) {
                activeInjectCancelHandle = null
            }
        }
    }

    private enum class PillState {
        READY,
        BUSY,
        ERROR,
        PAUSED
    }

    private fun updateInjectPillStyle(state: PillState) {
        val pill = collapsedPill ?: return
        pill.text = activity.getString(R.string.ai_translate_inject_pill_short)
        val (bgColor, strokeColor) = when (state) {
            PillState.READY -> 0xC814221B.toInt() to 0xCC4CD964.toInt()
            PillState.BUSY -> 0xD82A2010.toInt() to 0xEEFFB74D.toInt()
            PillState.ERROR -> 0xD82E1414.toInt() to 0xEEE86A5A.toInt()
            PillState.PAUSED -> 0xB81E2228.toInt() to 0x889AA4B2.toInt()
        }
        pill.background = GradientDrawable().apply {
            cornerRadius = dp(18).toFloat()
            setColor(bgColor)
            setStroke(dp(1), strokeColor)
        }
    }

    private fun updateOverlayPillStyle() {
        val pill = collapsedPill ?: return
        pill.text = activity.getString(R.string.ai_translate_pill_short)
        pill.background = GradientDrawable().apply {
            cornerRadius = dp(18).toFloat()
            setColor(0xC0141A24.toInt())
            setStroke(dp(1), 0x77FFFFFF)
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
                recordHistory(source, cached, fromCache = true)
                return
            }
        }

        cancelOverlayInFlight()
        val cancelHandle = OpenAiTranslateClient.CancelHandle()
        activeCancelHandle = cancelHandle
        setStatus(0xFFFFB74D.toInt(), activity.getString(R.string.ai_translate_status_translating))
        val contextSnapshot = synchronized(historyLock) { recentContext.toList() }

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
                flushCacheAsync()
                setStatus(0xFF4CD964.toInt(), activity.getString(R.string.ai_translate_status_done_ms, res.latencyMs))
                translatedTextView?.text = res.translatedText
                recordHistory(source, res.translatedText, fromCache = false)
            }.onFailure { err ->
                setStatus(0xFFE86A5A.toInt(), activity.getString(R.string.ai_translate_status_error))
                translatedTextView?.text = err.message ?: activity.getString(R.string.ai_translate_status_error)
            }
        }
    }

    private fun recordHistory(source: String, translated: String, fromCache: Boolean) {
        synchronized(historyLock) {
            if (history.peekFirst()?.source != source || history.peekFirst()?.translated != translated) {
                history.addFirst(HistoryItem(source, translated, fromCache))
                while (history.size > MAX_HISTORY_ITEMS) {
                    history.removeLast()
                }
            }
            if (recentContext.peekLast()?.first != source) {
                recentContext.addLast(source to translated)
                while (recentContext.size > AiTranslateConfig.MAX_CONTEXT_TURNS) {
                    recentContext.removeFirst()
                }
            }
        }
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
        val alphaByte = ((config.overlayAlphaPercent / 100f) * 255f).roundToInt().coerceIn(80, 255)
        val bgColor = (alphaByte shl 24) or 0x10141B
        card.background = GradientDrawable().apply {
            cornerRadius = dp(14).toFloat()
            setColor(bgColor)
            setStroke(dp(1), 0x44FFFFFF)
        }
        val sp = config.overlayFontSizeSp.toFloat()
        translatedTextView?.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp)
        originalTextView?.setTextSize(TypedValue.COMPLEX_UNIT_SP, (sp - 3f).coerceAtLeast(10f))
        renderOriginalText(currentSourceText)
        updateControlButtonStyles()
    }

    private fun updateControlButtonStyles() {
        btnToggleOriginal?.alpha = if (config.showOriginalText) 1.0f else 0.45f
        btnPause?.text = if (isPausedByUser) "▶" else "⏸"
    }

    private fun switchDisplayModeLive(newMode: String) {
        val key = config.gameKey.ifEmpty { activity.currentAiTranslateGameKey().orEmpty() }
        if (key.isNotEmpty()) {
            AiTranslateConfig.updateDisplayModeForGame(activity, key, newMode)
        }
        isCollapsed = false
        reloadConfigAndSync()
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
            setTextColor(0xCCCFD8E3.toInt())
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

        val retryBtn = makeTinyActionButton("↻") {
            val src = currentSourceText
            if (!src.isNullOrBlank()) {
                handleUtterance(src, forceRefresh = true)
            }
        }

        val pauseBtn = makeTinyActionButton("⏸") {
            togglePause()
        }
        btnPause = pauseBtn

        val histBtn = makeTinyActionButton(activity.getString(R.string.ai_translate_btn_history_short)) {
            showHistoryDialog()
        }

        val modeBtn = makeTinyActionButton(activity.getString(R.string.ai_translate_inject_pill_short)) {
            switchDisplayModeLive(AiTranslateConfig.MODE_INJECT)
        }

        val collapseBtn = makeTinyActionButton("—") {
            isCollapsed = true
            subtitleCard?.visibility = View.GONE
            collapsedPill?.visibility = View.VISIBLE
            updateOverlayPillStyle()
            clampViewsIntoParent()
        }

        headerRow.addView(dot)
        headerRow.addView(statusTv)
        headerRow.addView(origBtn)
        headerRow.addView(retryBtn)
        headerRow.addView(pauseBtn)
        headerRow.addView(histBtn)
        headerRow.addView(modeBtn)
        headerRow.addView(collapseBtn)

        val origTv = TextView(activity).apply {
            setTextColor(0xFFB5C0CE.toInt())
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

        attachDragListener(card, persistPosition = true, onClick = null)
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
                updateInjectPillStyle(PillState.PAUSED)
            } else {
                AiTranslateBridge.setInjectTranslator(this)
                AiTranslateBridge.setInjectEnabled(true)
                updateInjectPillStyle(
                    if (config.isReadyToTranslate()) PillState.READY else PillState.ERROR
                )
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

    private fun buildCollapsedPill(): TextView {
        val pill = TextView(activity).apply {
            text = activity.getString(R.string.ai_translate_pill_short)
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = GradientDrawable().apply {
                cornerRadius = dp(18).toFloat()
                setColor(0xC0141A24.toInt())
                setStroke(dp(1), 0x77FFFFFF)
            }
            visibility = View.GONE
            elevation = dp(6).toFloat()
            layoutParams = FrameLayout.LayoutParams(
                dp(38),
                dp(38),
                Gravity.TOP or Gravity.START
            ).apply {
                leftMargin = dp(16)
                topMargin = dp(72)
            }
        }
        attachDragListener(pill, persistPosition = false) {
            if (config.isInjectMode) {
                showInjectQuickMenu()
            } else {
                isCollapsed = false
                collapsedPill?.visibility = View.GONE
                subtitleCard?.visibility = View.VISIBLE
                clampViewsIntoParent()
            }
        }
        return pill
    }

    private fun showInjectQuickMenu() {
        if (activity.isFinishing || activity.isDestroyed) return
        dismissActiveDialog()
        val pauseLabel = activity.getString(
            if (isPausedByUser) R.string.ai_translate_menu_resume else R.string.ai_translate_menu_pause
        )
        val items = arrayOf(
            activity.getString(R.string.ai_translate_history_title),
            pauseLabel,
            activity.getString(R.string.ai_translate_menu_switch_overlay)
        )
        val errSuffix = lastInjectError?.takeIf { it.isNotBlank() }?.let { "\n$it" }.orEmpty()
        val title = activity.getString(R.string.ai_translate_mode_inject) + errSuffix
        val dlg = AlertDialog.Builder(activity)
            .setTitle(title)
            .setItems(items) { _, which ->
                when (which) {
                    0 -> showHistoryDialog()
                    1 -> togglePause()
                    2 -> switchDisplayModeLive(AiTranslateConfig.MODE_OVERLAY)
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .create()
        showImmersiveDialog(dlg)
    }

    private fun makeTinyActionButton(label: String, onClick: () -> Unit): TextView {
        return TextView(activity).apply {
            text = label
            setTextColor(0xEEFFFFFF.toInt())
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            setPadding(dp(7), dp(3), dp(7), dp(3))
            background = GradientDrawable().apply {
                cornerRadius = dp(8).toFloat()
                setColor(0x28FFFFFF)
            }
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                marginStart = dp(5)
            }
            setOnClickListener { onClick() }
        }
    }

    private fun attachDragListener(
        target: View,
        persistPosition: Boolean,
        onClick: (() -> Unit)?
    ) {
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
                    if (dragging && persistPosition) {
                        val maxLeft = (parent.width - v.width).coerceAtLeast(1)
                        val maxTop = (parent.height - v.height).coerceAtLeast(1)
                        val xf = lp.leftMargin.toFloat() / maxLeft.toFloat()
                        val yf = lp.topMargin.toFloat() / maxTop.toFloat()
                        AiTranslateConfig.updateOverlayPosition(activity, xf, yf)
                        config = config.copy(overlayPosXFraction = xf, overlayPosYFraction = yf)
                    } else if (!dragging) {
                        onClick?.invoke()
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
        val pw = parent.width
        val ph = parent.height
        if (pw <= 0 || ph <= 0) return
        listOfNotNull(subtitleCard, collapsedPill).forEach { v ->
            if (v.width <= 0 || v.height <= 0) return@forEach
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
    }

    private fun showHistoryDialog() {
        if (activity.isFinishing || activity.isDestroyed) return
        dismissActiveDialog()
        val snapshot = synchronized(historyLock) { history.toList() }
        val text = if (snapshot.isEmpty()) {
            activity.getString(R.string.ai_translate_history_empty)
        } else {
            snapshot.joinToString("\n\n") { item ->
                buildString {
                    append(item.translated)
                    append("\n")
                    append("原: ").append(item.source)
                }
            }
        }
        val scroll = ScrollView(activity).apply {
            setPadding(dp(18), dp(12), dp(18), dp(8))
        }
        val tv = TextView(activity).apply {
            this.text = text
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            setLineSpacing(0f, 1.25f)
            setTextIsSelectable(true)
        }
        scroll.addView(tv)
        val dlg = AlertDialog.Builder(activity)
            .setTitle(R.string.ai_translate_history_title)
            .setView(scroll)
            .setPositiveButton(R.string.ok, null)
            .create()
        showImmersiveDialog(dlg)
    }

    private fun showImmersiveDialog(dlg: AlertDialog) {
        dlg.window?.setFlags(
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
        )
        try {
            dlg.show()
            @Suppress("DEPRECATION")
            dlg.window?.decorView?.systemUiVisibility = activity.window.decorView.systemUiVisibility
            dlg.window?.clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE)
            activeDialog = dlg
        } catch (_: Throwable) {
        }
    }

    private fun dismissActiveDialog() {
        activeDialog?.let { dlg ->
            try {
                if (dlg.isShowing) dlg.dismiss()
            } catch (_: Throwable) {
            }
        }
        activeDialog = null
    }

    private fun dp(value: Int): Int =
        (value * activity.resources.displayMetrics.density).roundToInt()
}
