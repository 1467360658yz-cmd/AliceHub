package io.github.kichikuou.xsystem4

import android.content.Context
import android.graphics.Canvas
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.util.AttributeSet
import android.view.View
import java.util.Locale
import kotlin.math.max

/** Actual elapsed time on the x-axis, frame time in ms on the y-axis. */
class FrameTimeChart(context: Context, attrs: AttributeSet?) : View(context, attrs) {
    private val dp = resources.displayMetrics.density
    private val accent = UiKit.primaryColor(context)
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply { textSize = 11 * dp }
    private val dashed = DashPathEffect(floatArrayOf(4 * dp, 3 * dp), 0f)
    private val path = Path()
    private var times = floatArrayOf()
    private var duration = 0f
    private var budget = 0f
    private var ceiling = 0f

    fun setSamples(timesMs: FloatArray, targetFps: Int) {
        times = timesMs
        duration = times.sum()
        budget = 1000f / targetFps.coerceAtLeast(1)
        ceiling = max(budget * 1.5f, times.maxOrNull() ?: 0f)
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (duration <= 0f) return
        val top = 8 * dp
        val bottom = height - 20 * dp
        val left = 40 * dp
        val right = width - 4 * dp
        fun y(ms: Float) = bottom - ms / ceiling * (bottom - top)
        paint.style = Paint.Style.FILL
        paint.color = context.getColor(R.color.ui_text_secondary)
        paint.textAlign = Paint.Align.RIGHT
        canvas.drawText(String.format(Locale.US, "%.1f", ceiling), left - 5 * dp, top + 4 * dp, paint)
        canvas.drawText("0", left - 5 * dp, bottom + 4 * dp, paint)
        canvas.drawText(String.format(Locale.US, "%.1f s", duration / 1000f), right, height - 3 * dp, paint)
        paint.textAlign = Paint.Align.LEFT
        canvas.drawText("0 s", left, height - 3 * dp, paint)
        paint.strokeWidth = dp
        paint.color = UiKit.withAlpha(accent, 45)
        canvas.drawLine(left, top, right, top, paint)
        canvas.drawLine(left, bottom, right, bottom, paint)
        if (bottom - y(budget) > 14 * dp) {
            paint.color = accent
            paint.textAlign = Paint.Align.RIGHT
            canvas.drawText(String.format(Locale.US, "%.1f", budget), left - 5 * dp, y(budget) + 4 * dp, paint)
        }
        paint.color = UiKit.withAlpha(accent, 145)
        paint.pathEffect = dashed
        canvas.drawLine(left, y(budget), right, y(budget), paint)
        paint.pathEffect = null

        var elapsed = 0f
        path.rewind()
        path.moveTo(left, y(times[0]))
        for (ms in times) {
            elapsed += ms
            path.lineTo(left + (right - left) * elapsed / duration, y(ms))
        }
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = 1.5f * dp
        paint.strokeJoin = Paint.Join.ROUND
        paint.color = accent
        canvas.drawPath(path, paint)
        path.lineTo(right, bottom)
        path.lineTo(left, bottom)
        path.close()
        paint.style = Paint.Style.FILL
        paint.color = UiKit.withAlpha(accent, 24)
        canvas.drawPath(path, paint)
    }
}
