package io.github.kichikuou.xsystem4

/** One phase. All rates are based on successful swaps, never on UI callbacks. */
class RenderTestResult private constructor(
    val height: Int,
    val sprites: Int,
    val targetFps: Int,
    val nativeMb: Long,
    val javaMb: Long,
    val refreshHz: Float,
    val intervalsUs: IntArray
) {
    val elapsedUs = intervalsUs.sumOf { it.toLong() }
    val averageFps = intervalsUs.size * 1_000_000.0 / elapsedUs
    val frameTimesMs = FloatArray(intervalsUs.size) { intervalsUs[it] / 1000f }
    val minFps: Double
    val p50Ms: Double
    val p95Ms: Double
    val p99Ms: Double
    val maxMs: Double
    val low1Fps: Double
    // Use an exact rational threshold, avoiding e.g. 16667 us being flagged as a hitch at 60 Hz.
    val lateFrames = intervalsUs.count { it * targetFps.toLong() > 1_500_000L }
    val latePercent = 100.0 * lateFrames / intervalsUs.size
    val stalls = intervalsUs.count { it >= 50_000 }

    init {
        // Count swaps in (0, 1s], (1s, 2s], ... including empty seconds, excluding the partial tail.
        val perSecond = IntArray((elapsedUs / 1_000_000L).toInt())
        var at = 0L
        for (interval in intervalsUs) {
            at += interval
            val index = ((at - 1) / 1_000_000L).toInt()
            if (index < perSecond.size) perSecond[index]++
        }
        minFps = perSecond.minOrNull()!!.toDouble()
        val sorted = intervalsUs.sortedArray()
        p50Ms = percentileMs(sorted, 50)
        p95Ms = percentileMs(sorted, 95)
        p99Ms = percentileMs(sorted, 99)
        maxMs = sorted.last() / 1000.0
        val slowCount = (sorted.size + 99) / 100
        var slowUs = 0L
        for (i in sorted.size - slowCount until sorted.size) slowUs += sorted[i]
        low1Fps = 1_000_000.0 * slowCount / slowUs
    }

    companion object {
        // Same nearest-rank rule as frame_stats.h.
        internal fun percentileMs(sorted: IntArray, p: Int) =
            sorted[(sorted.size * p - 1) / 100] / 1000.0

        @JvmStatic
        fun fromSamples(
            height: Int, sprites: Int, targetFps: Int, nativeMb: Long, javaMb: Long,
            refreshHz: Float, intervalsUs: IntArray
        ): RenderTestResult? {
            if (targetFps <= 0 || intervalsUs.any { it <= 0 } ||
                intervalsUs.sumOf { it.toLong() } !in 1_000_000L..60_000_000L) return null
            return RenderTestResult(height, sprites, targetFps, nativeMb, javaMb, refreshHz, intervalsUs)
        }
    }
}
