package io.github.kichikuou.xsystem4

import android.content.Intent

/** A complete measurement. Only primitive extras cross the SDL process boundary. */
class RenderTestResult(
    val height: Int,
    val sprites: Int,
    val targetFps: Int,
    val averageFps: Double,
    val minFps: Double,
    val p95Ms: Double,
    val p99Ms: Double,
    val nativeMb: Long,
    val javaMb: Long,
    val refreshHz: Float,
    val frameTimesMs: FloatArray
) {
    fun toIntent() = Intent()
        .putExtra(System4RenderActivity.EXTRA_HEIGHT, height)
        .putExtra(System4RenderActivity.EXTRA_SPRITES, sprites)
        .putExtra("targetFps", targetFps)
        .putExtra("averageFps", averageFps)
        .putExtra("minFps", minFps)
        .putExtra("p95Ms", p95Ms)
        .putExtra("p99Ms", p99Ms)
        .putExtra("nativeMb", nativeMb)
        .putExtra("javaMb", javaMb)
        .putExtra("refreshHz", refreshHz)
        .putExtra("frameTimesMs", frameTimesMs)

    companion object {
        @JvmStatic
        fun fromIntent(data: Intent?): RenderTestResult? {
            val times = data?.getFloatArrayExtra("frameTimesMs") ?: return null
            if (times.isEmpty()) return null
            return RenderTestResult(
                data.getIntExtra(System4RenderActivity.EXTRA_HEIGHT, 0),
                data.getIntExtra(System4RenderActivity.EXTRA_SPRITES, 0),
                data.getIntExtra("targetFps", 0),
                data.getDoubleExtra("averageFps", 0.0),
                data.getDoubleExtra("minFps", 0.0),
                data.getDoubleExtra("p95Ms", 0.0),
                data.getDoubleExtra("p99Ms", 0.0),
                data.getLongExtra("nativeMb", 0),
                data.getLongExtra("javaMb", 0),
                data.getFloatExtra("refreshHz", 0f),
                times
            )
        }

        @JvmStatic
        fun fromSamples(
            height: Int, sprites: Int, targetFps: Int, nativeMb: Long, javaMb: Long,
            refreshHz: Float, intervalsUs: IntArray
        ): RenderTestResult? {
            // Count actual presentations in (0, 1s], (1s, 2s], ... . Include empty
            // seconds during a stall, but never count the partial tail as a full second.
            if (intervalsUs.any { it <= 0 }) return null
            val elapsed = intervalsUs.sumOf { it.toLong() }
            val seconds = (elapsed / 1_000_000L).toInt()
            if (seconds == 0) return null
            val perSecond = IntArray(seconds)
            var presentedAt = 0L
            for (interval in intervalsUs) {
                presentedAt += interval
                val index = ((presentedAt - 1) / 1_000_000L).toInt()
                if (index < seconds) perSecond[index]++
            }
            val sorted = intervalsUs.sortedArray()
            // Same nearest-rank rule as frame_stats.h, over the full measurement.
            fun percentile(p: Int) = sorted[(sorted.size * p - 1) / 100] / 1000.0
            return RenderTestResult(
                height, sprites, targetFps, intervalsUs.size * 1_000_000.0 / elapsed,
                perSecond.minOrNull()!!.toDouble(), percentile(95), percentile(99), nativeMb, javaMb,
                refreshHz, FloatArray(intervalsUs.size) { intervalsUs[it] / 1000f }
            )
        }
    }
}
