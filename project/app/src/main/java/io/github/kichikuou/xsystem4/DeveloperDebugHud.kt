package io.github.kichikuou.xsystem4

import android.app.Activity
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Debug
import android.os.Handler
import android.os.Looper
import android.util.Size
import android.util.TypedValue
import android.view.Choreographer
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.TextView
import java.util.Locale
import kotlin.math.roundToInt

/**
 * Click-through in-game developer debug overlay attached to [XSystem4Activity] when
 * [DeveloperConfig.Config.showPerfHud] or [DeveloperConfig.Config.showTouchDebug] is enabled.
 *
 * - Performance HUD: displays FPS, mean and P95/P99 frame times, engine type, resolution, native/JVM
 *   heap usage, and active developer overrides in the top-right corner without blocking input.
 * - Touch Debug Overlay: draws live crosshairs, pointer IDs, raw pixel coordinates, and
 *   normalized viewport coordinates on every touch event without consuming the event.
 */
internal class DeveloperDebugHud @JvmOverloads constructor(
    private val activity: Activity,
    private val engineLabel: String,
    private val config: DeveloperConfig.Config,
    private val renderSize: Size? = null
) {
    companion object {
        @JvmStatic
        external fun nativeGetRenderedFrameCount(): Long

        @JvmStatic
        private external fun nativeSetFrameStatsEnabled(enabled: Boolean)

        @JvmStatic
        private external fun nativeGetFramePercentiles(): Long

        // The native snapshot packs P95 and P99 in microseconds, high word first.
        fun formatFramePercentiles(packed: Long): String? {
            val p95 = packed ushr 32
            val p99 = packed and 0xffffffffL
            if (p95 == 0L || p99 < p95) return null
            return String.format(Locale.US, "P95 %.1f ms  P99 %.1f ms", p95 / 1000.0, p99 / 1000.0)
        }

        internal fun readNativeRenderedFrameCount(): Long = try {
            nativeGetRenderedFrameCount()
        } catch (_: Throwable) {
            -1L
        }
    }

    private val mainHandler = Handler(Looper.getMainLooper())
    private var rootContainer: FrameLayout? = null
    private var hudTextView: TextView? = null
    private var touchOverlayView: TouchDebugOverlayView? = null

    private var attached = false
    private var sampling = false
    private var usingNativeFrameCounter = false
    private var collectingFrameStats = false
    private var framePercentiles = 0L
    private var lastNativeFrameCount = -1L
    private var lastNativeSampleNs = 0L
    private var nativeRenderedFps = 0.0
    private var nativeFrameMs = 0.0

    private var lastFrameNs = 0L
    private var emaFrameMs = 16.67
    private var frameCountWindow = 0
    private var fpsWindowStartNs = 0L
    private var measuredUiHz = 0.0

    private val frameCallback = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (!sampling || usingNativeFrameCounter || activity.isFinishing || activity.isDestroyed) return
            if (lastFrameNs > 0L) {
                val deltaMs = (frameTimeNanos - lastFrameNs) / 1_000_000.0
                if (deltaMs in 0.5..500.0) {
                    emaFrameMs = emaFrameMs * 0.85 + deltaMs * 0.15
                }
            }
            lastFrameNs = frameTimeNanos
            if (fpsWindowStartNs == 0L) {
                fpsWindowStartNs = frameTimeNanos
                frameCountWindow = 0
            } else {
                frameCountWindow++
                val windowNs = frameTimeNanos - fpsWindowStartNs
                if (windowNs >= 500_000_000L) {
                    measuredUiHz = frameCountWindow * 1_000_000_000.0 / windowNs.toDouble()
                    fpsWindowStartNs = frameTimeNanos
                    frameCountWindow = 0
                }
            }
            Choreographer.getInstance().postFrameCallback(this)
        }
    }

    private val hudTicker = object : Runnable {
        override fun run() {
            if (!sampling || activity.isFinishing || activity.isDestroyed) return
            sampleNativeFrameCounter()
            updateHudText()
            mainHandler.postDelayed(this, 500L)
        }
    }

    private fun setFrameStatsEnabled(enabled: Boolean) {
        collectingFrameStats = try {
            nativeSetFrameStatsEnabled(enabled)
            enabled
        } catch (_: UnsatisfiedLinkError) {
            // Older native engines may expose only the FPS counter.
            false
        }
        framePercentiles = 0L
    }

    private fun sampleNativeFrameCounter() {
        val count = readNativeRenderedFrameCount()
        if (count < 0L) return
        val nowNs = System.nanoTime()
        if (!usingNativeFrameCounter || count < lastNativeFrameCount) {
            usingNativeFrameCounter = true
            setFrameStatsEnabled(true)
            try {
                Choreographer.getInstance().removeFrameCallback(frameCallback)
            } catch (_: Throwable) {
            }
            lastNativeFrameCount = count
            lastNativeSampleNs = nowNs
            nativeRenderedFps = 0.0
            nativeFrameMs = 0.0
            return
        }
        val elapsedNs = nowNs - lastNativeSampleNs
        if (elapsedNs >= 200_000_000L) {
            val delta = (count - lastNativeFrameCount).coerceAtLeast(0L)
            nativeRenderedFps = delta * 1_000_000_000.0 / elapsedNs.toDouble()
            nativeFrameMs = if (delta > 0L) (elapsedNs / 1_000_000.0) / delta.toDouble() else 0.0
            framePercentiles = if (collectingFrameStats && delta > 0) {
                try {
                    nativeGetFramePercentiles()
                } catch (_: UnsatisfiedLinkError) {
                    setFrameStatsEnabled(false)
                    0L
                }
            } else 0L
            lastNativeFrameCount = count
            lastNativeSampleNs = nowNs
        }
    }

    fun attach() {
        if (attached) return
        if (!config.showPerfHud && !config.showTouchDebug) return
        if (activity.isFinishing || activity.isDestroyed) return

        val density = activity.resources.displayMetrics.density
        fun dp(v: Int): Int = (v * density).toInt()

        val container = FrameLayout(activity).apply {
            isClickable = false
            isFocusable = false
            importantForAccessibility = View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
        }

        if (config.showTouchDebug) {
            val touchView = TouchDebugOverlayView(activity).apply {
                isClickable = false
                isFocusable = false
            }
            container.addView(
                touchView,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT
                )
            )
            touchOverlayView = touchView
        }

        if (config.showPerfHud) {
            val tv = TextView(activity).apply {
                setTextColor(0xFFE8F5E9.toInt())
                setTextSize(TypedValue.COMPLEX_UNIT_DIP, 10.5f)
                typeface = Typeface.MONOSPACE
                setLineSpacing(dp(1).toFloat(), 1.05f)
                setPadding(dp(8), dp(5), dp(8), dp(5))
                isClickable = false
                isFocusable = false
                background = GradientDrawable().apply {
                    cornerRadius = dp(8).toFloat()
                    setColor(0xB8101418.toInt())
                    setStroke(dp(1).coerceAtLeast(1), 0x4D80CBC4)
                }
            }
            val lp = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP or Gravity.END
            ).apply {
                topMargin = dp(10)
                rightMargin = dp(10)
            }
            container.addView(tv, lp)
            hudTextView = tv
        }

        activity.addContentView(
            container,
            FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        )
        rootContainer = container
        attached = true

        onResume()
    }

    fun onResume() {
        if (!attached || sampling || !config.showPerfHud || activity.isFinishing || activity.isDestroyed) return
        sampling = true
        sampleNativeFrameCounter()
        updateHudText()
        if (!usingNativeFrameCounter) {
            Choreographer.getInstance().postFrameCallback(frameCallback)
        }
        mainHandler.postDelayed(hudTicker, 500L)
    }

    fun onPause() {
        if (!sampling) return
        sampling = false
        mainHandler.removeCallbacks(hudTicker)
        Choreographer.getInstance().removeFrameCallback(frameCallback)
        if (collectingFrameStats) setFrameStatsEnabled(false)
        usingNativeFrameCounter = false
        lastFrameNs = 0L
        fpsWindowStartNs = 0L
        measuredUiHz = 0.0
        emaFrameMs = 16.67
    }

    fun observeTouch(event: MotionEvent?) {
        if (!attached || event == null) return
        touchOverlayView?.observeTouch(event)
    }

    fun detach() {
        if (!attached) return
        onPause()
        attached = false
        rootContainer?.let { view ->
            (view.parent as? ViewGroup)?.removeView(view)
        }
        rootContainer = null
        hudTextView = null
        touchOverlayView = null
    }

    private fun updateHudText() {
        val tv = hudTextView ?: return
        val dm = activity.resources.displayMetrics
        val nativeMb = Debug.getNativeHeapAllocatedSize() / (1024.0 * 1024.0)
        val rt = Runtime.getRuntime()
        val jvmMb = (rt.totalMemory() - rt.freeMemory()) / (1024.0 * 1024.0)
        val flags = buildList {
            if (config.fullLogEnabled) add("LOG")
            if (config.glesDebugEnabled) add("GLDBG")
            if (config.forceRgbaFbo) add("RGBA")
            if (config.vsyncOverride != DeveloperConfig.VSYNC_AUTO) add("VSYNC:${config.vsyncOverride}")
            if (config.audioDriverOverride != DeveloperConfig.AUDIO_AUTO) add("AUD:${config.audioDriverOverride}")
            if (config.showTouchDebug) add("TOUCH")
        }
        val line1 = if (usingNativeFrameCounter) {
            if (nativeRenderedFps > 0.05) {
                String.format(
                    Locale.US,
                    "%s  %.1f FPS (%.1f ms)",
                    engineLabel,
                    nativeRenderedFps,
                    nativeFrameMs
                )
            } else {
                String.format(Locale.US, "%s  0.0 FPS (idle)", engineLabel)
            }
        } else {
            val hzVal = if (measuredUiHz > 0.1) measuredUiHz else (1000.0 / emaFrameMs.coerceAtLeast(1.0))
            String.format(
                Locale.US,
                "%s  %.1f UI-Hz (%.1f ms)",
                engineLabel,
                hzVal,
                emaFrameMs
            )
        }
        val line2 = String.format(
            Locale.US,
            "%dx%d  Nat:%.0fM  JVM:%.0fM",
            renderSize?.width ?: dm.widthPixels,
            renderSize?.height ?: dm.heightPixels,
            nativeMb,
            jvmMb
        )
        tv.text = buildString {
            appendLine(line1)
            // The app-visible refresh rate may change without a surface resize.
            append("Cap ").append(config.targetFps).append(" FPS")
            tv.display?.refreshRate?.takeIf { it.isFinite() && it > 0f }?.let {
                append("  App ").append(it.roundToInt()).append(" Hz")
            }
            appendLine()
            formatFramePercentiles(framePercentiles)?.let { appendLine(it) }
            append(line2)
            if (flags.isNotEmpty()) append("\n").append(flags.joinToString(" · "))
        }
    }

    private class TouchDebugOverlayView(context: Context) : View(context) {
        private data class PointerSample(val id: Int, val x: Float, val y: Float)

        private val pointers = ArrayList<PointerSample>(4)
        private val density = context.resources.displayMetrics.density
        private val linePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xAA00E5FF.toInt()
            strokeWidth = maxOf(1f, density * 1.2f)
            style = Paint.Style.STROKE
        }
        private val circlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xCCFFEB3B.toInt()
            strokeWidth = maxOf(1.5f, density * 1.8f)
            style = Paint.Style.STROKE
        }
        private val labelBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xB8101418.toInt()
            style = Paint.Style.FILL
        }
        private val labelTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            textSize = density * 10.5f
            typeface = Typeface.MONOSPACE
        }

        fun observeTouch(ev: MotionEvent) {
            pointers.clear()
            val action = ev.actionMasked
            val upIdx = if (action == MotionEvent.ACTION_POINTER_UP || action == MotionEvent.ACTION_UP) {
                ev.actionIndex
            } else {
                -1
            }
            if (action != MotionEvent.ACTION_CANCEL) {
                for (i in 0 until ev.pointerCount) {
                    if (i == upIdx) continue
                    pointers.add(PointerSample(ev.getPointerId(i), ev.getX(i), ev.getY(i)))
                }
            }
            invalidate()
        }

        override fun onDraw(canvas: Canvas) {
            if (pointers.isEmpty()) return
            val w = width.coerceAtLeast(1).toFloat()
            val h = height.coerceAtLeast(1).toFloat()
            val radius = density * 18f
            val padH = density * 6f
            val padV = density * 4f
            for (p in pointers) {
                canvas.drawLine(0f, p.y, w, p.y, linePaint)
                canvas.drawLine(p.x, 0f, p.x, h, linePaint)
                canvas.drawCircle(p.x, p.y, radius, circlePaint)
                val label = String.format(
                    Locale.US,
                    "#%d (%.0f, %.0f) [%.3f, %.3f]",
                    p.id,
                    p.x,
                    p.y,
                    p.x / w,
                    p.y / h
                )
                val textW = labelTextPaint.measureText(label)
                val textH = labelTextPaint.textSize
                val boxLeft = (p.x + radius + density * 6f).coerceIn(density * 6f, (w - textW - padH * 2f - density * 6f).coerceAtLeast(density * 6f))
                val boxTop = (p.y - radius - textH - padV * 2f).coerceIn(density * 6f, (h - textH - padV * 2f - density * 6f).coerceAtLeast(density * 6f))
                canvas.drawRoundRect(
                    boxLeft,
                    boxTop,
                    boxLeft + textW + padH * 2f,
                    boxTop + textH + padV * 2f,
                    density * 5f,
                    density * 5f,
                    labelBgPaint
                )
                canvas.drawText(label, boxLeft + padH, boxTop + padV + textH * 0.85f, labelTextPaint)
            }
        }
    }
}
