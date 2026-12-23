package io.github.kichikuou.xsystem4

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import android.util.TypedValue
import android.view.View
import android.view.accessibility.AccessibilityNodeInfo
import kotlin.math.ceil
import io.github.kichikuou.xsystem4.RenderBenchmark.Companion.PHASE_MS
import io.github.kichikuou.xsystem4.RenderBenchmark.Companion.TOTAL_MS
import io.github.kichikuou.xsystem4.RenderBenchmark.Companion.WARMUP_MS

/** Static between the render activity's existing quarter-second memory samples. */
class RenderTestProgressView(context: Context) : View(context) {
    companion object {
        @JvmStatic fun stageAt(elapsedMs: Long): Int = when {
            elapsedMs < 0 -> R.string.render_progress_preparing
            elapsedMs < TOTAL_MS && elapsedMs % PHASE_MS < WARMUP_MS -> R.string.render_progress_warmup
            elapsedMs < TOTAL_MS -> R.string.render_progress_measuring
            else -> R.string.render_progress_finishing
        }

        @JvmStatic fun secondsLeft(elapsedMs: Long): Int =
            ((TOTAL_MS - elapsedMs.coerceIn(0L, TOTAL_MS) + 999L) / 1000L).toInt()
    }

    private val dp = resources.displayMetrics.density
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, 14f, resources.displayMetrics)
        typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        fontFeatureSettings = "tnum"
    }
    private val inset = 17f * dp
    private val lineHeight = ceil(text.descent() - text.ascent())
    private fun stageLabel(ms: Long): String {
        val label = context.getString(stageAt(ms))
        if (ms !in 0L until TOTAL_MS) return label
        val index = (ms / PHASE_MS).toInt()
        return context.getString(R.string.bench_progress, index + 1,
            context.getString(RenderBenchmark.labels[index]), label)
    }

    private val minLabelWidth = (listOf(-1L, TOTAL_MS) + RenderBenchmark.labels.indices.flatMap {
        listOf(it * PHASE_MS, it * PHASE_MS + WARMUP_MS)
    }).maxOf { text.measureText(stageLabel(it)) } + text.measureText(remainingLabel(secondsLeft(0))) + 36f * dp
    private var stacked = false
    private var elapsed = -2L
    private var stage = ""
    private var remaining = ""

    init {
        importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_YES
        setElapsedMs(-1L)
    }

    private fun remainingLabel(seconds: Int) =
        resources.getQuantityString(R.plurals.render_progress_remaining, seconds, seconds)

    fun setElapsedMs(elapsedMs: Long) {
        val next = elapsedMs.coerceIn(-1L, TOTAL_MS)
        if (next == elapsed) return
        if (elapsed < -1L || stageAt(next) != stageAt(elapsed) || secondsLeft(next) != secondsLeft(elapsed)) {
            stage = stageLabel(next)
            remaining = remainingLabel(secondsLeft(next))
            contentDescription = "$stage, $remaining"
        }
        elapsed = next
        invalidate()
    }

    override fun onInitializeAccessibilityNodeInfo(info: AccessibilityNodeInfo) {
        super.onInitializeAccessibilityNodeInfo(info)
        info.className = "android.widget.ProgressBar"
        if (elapsed >= 0) {
            @Suppress("DEPRECATION")
            info.rangeInfo = AccessibilityNodeInfo.RangeInfo.obtain(
                AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_FLOAT, 0f, TOTAL_MS.toFloat(), elapsed.toFloat()
            )
        }
    }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val preferred = maxOf(340f * dp, minLabelWidth + 2 * inset)
        val width = resolveSize(ceil(preferred).toInt(), widthMeasureSpec)
        stacked = width < minLabelWidth + 2 * inset
        val height = 38f * dp + lineHeight * (if (stacked) 2 else 1)
        setMeasuredDimension(width, resolveSize(ceil(height).toInt(), heightMeasureSpec))
    }

    override fun onDraw(canvas: Canvas) {
        val radius = 18f * dp
        val edge = 0.5f * dp
        paint.color = 0xE6191D36.toInt()
        canvas.drawRoundRect(edge, edge, width - edge, height - edge, radius, radius, paint)
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = dp
        paint.color = 0x40FDE4F6
        canvas.drawRoundRect(edge, edge, width - edge, height - edge, radius, radius, paint)
        paint.style = Paint.Style.FILL

        val top = 12f * dp
        val baseline = top - text.ascent()
        drawBlossom(canvas, inset + 7f * dp, top + lineHeight / 2)
        text.textAlign = Paint.Align.LEFT
        text.color = 0xFFFFF8FC.toInt()
        canvas.drawText(stage, inset + 22f * dp, baseline, text)
        text.textAlign = Paint.Align.RIGHT
        text.color = 0xFFFFD3E6.toInt()
        canvas.drawText(remaining, width - inset, baseline + if (stacked) lineHeight else 0f, text)

        val gap = 4f * dp
        val segment = (width - 2 * inset - gap * 4) / 5
        for (i in 0 until 5) {
            val start = inset + i * (segment + gap)
            drawSegment(canvas, start, start + segment,
                (elapsed - i * PHASE_MS).toFloat() / PHASE_MS, 0xFFFFACD0.toInt())
        }
    }

    private fun drawSegment(canvas: Canvas, start: Float, end: Float, fraction: Float, color: Int) {
        val radius = 2.5f * dp
        val bottom = height - 13f * dp
        val top = bottom - 2 * radius
        paint.color = 0x42EFDDF9
        canvas.drawRoundRect(start, top, end, bottom, radius, radius, paint)
        if (fraction > 0f) {
            paint.color = color
            val fill = maxOf(2 * radius, (end - start) * fraction)
            canvas.drawRoundRect(start, top, minOf(end, start + fill), bottom, radius, radius, paint)
        }
    }

    private fun drawBlossom(canvas: Canvas, x: Float, y: Float) {
        canvas.save()
        canvas.translate(x, y)
        paint.color = 0xFFFFB9D7.toInt()
        repeat(5) {
            canvas.drawOval(-2.45f * dp, -7.4f * dp, 2.45f * dp, -0.65f * dp, paint)
            canvas.rotate(72f)
        }
        paint.color = 0xFFFFEDCE.toInt()
        canvas.drawCircle(0f, 0f, 1.6f * dp, paint)
        canvas.restore()
    }
}
