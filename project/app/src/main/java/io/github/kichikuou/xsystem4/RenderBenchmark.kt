package io.github.kichikuou.xsystem4

import android.content.Intent
import android.os.Build
import android.util.JsonWriter
import java.io.Writer
import kotlin.math.roundToInt

/** The SDL process sends exactly one bounded buffer. Keep it in acquisition order for export. */
class RenderBenchmark private constructor(
    val data: Intent,
    val phases: List<Phase>,
    val renderer: String,
    val minHz: Float,
    val maxHz: Float,
    val options: String
) {
    class Phase(val result: RenderTestResult, val drawP95: Double, val cpuP95: Double?,
                val swapP95: Double, val gpuP95: Double?, val gpuSamples: Int, val retries: Long)

    val baseline = phases.first().result
    val repeatDeltaMs = phases.last().result.p95Ms - baseline.p95Ms
    val comparisonKey = listOf(SCHEMA, Build.MODEL, Build.VERSION.SDK_INT, renderer,
        baseline.height, baseline.sprites, baseline.targetFps, options, minHz.roundToInt(), maxHz.roundToInt()
    ).joinToString("|")

    // Refuse comparisons across refresh changes and unknown display rates.
    val stableDisplay = minHz > 0 && maxHz - minHz < 1f
    val worstIndex = phases.indices.maxWithOrNull(compareBy<Int> { phases[it].result.latePercent }
        .thenBy { phases[it].result.p99Ms }.thenBy { phases[it].result.maxMs }) ?: 0

    fun writeJson(output: Writer) {
        val raw = requireNotNull(data.getIntArrayExtra("trace"))
        val writer = JsonWriter(output)
        with(writer) {
            beginObject()
            name("schema").value(SCHEMA)
            name("version").value(BuildConfig.VERSION_NAME)
            name("recordedUnixMs").value(data.getLongExtra("recorded", 0L))
            name("model").value(Build.MODEL)
            name("androidApi").value(Build.VERSION.SDK_INT.toLong())
            name("renderer").value(renderer)
            name("renderOptions").value(options)
            name("width").value(baseline.height * 16L / 9)
            name("height").value(baseline.height.toLong())
            name("baseSprites").value(baseline.sprites.toLong())
            name("targetFps").value(baseline.targetFps.toLong())
            name("refreshMinHz").value(minHz.toDouble())
            name("refreshMaxHz").value(maxHz.toDouble())
            name("peakSampledNativeMiB").value(baseline.nativeMb)
            name("peakSampledJavaMiB").value(baseline.javaMb)
            name("warmupMsPerPhase").value(WARMUP_MS)
            name("measurementMsPerPhase").value(SAMPLE_MS)
            name("repeatP95DeltaMs").value(repeatDeltaMs)
            name("columns").beginArray()
            for (column in listOf("swapIntervalUs", "drawWallUs", "drawThreadCpuUs",
                    "swapIncludingPacingUs", "sceneGpuUs", "failedSwaps")) value(column)
            endArray()
            name("phases").beginArray()
            var offset = 0
            for ((index, phase) in phases.withIndex()) {
                val r = phase.result
                beginObject()
                name("workload").value(IDS[index])
                name("sprites").value(spriteCount(index, r.sprites).toLong())
                name("extraFullscreenLayers").value(if (index == 2) layers(r.sprites).toLong() else 0L)
                name("uploadBytesPerFrame").value(if (index == 3) uploadKiB(r.sprites) * 1024L else 0L)
                name("elapsedUs").value(r.elapsedUs)
                name("frames").value(r.intervalsUs.size.toLong())
                name("fps").value(r.averageFps)
                name("minFullSecondFps").value(r.minFps)
                name("slowest1PercentFps").value(r.low1Fps)
                name("p50Ms").value(r.p50Ms)
                name("p95Ms").value(r.p95Ms)
                name("p99Ms").value(r.p99Ms)
                name("maxMs").value(r.maxMs)
                name("over1p5Budgets").value(r.lateFrames.toLong())
                name("atLeast50Ms").value(r.stalls.toLong())
                name("drawWallP95Ms").value(phase.drawP95)
                name("drawThreadCpuP95Ms").value(phase.cpuP95 as Number?)
                name("swapIncludingPacingP95Ms").value(phase.swapP95)
                name("sceneGpuP95Ms").value(phase.gpuP95 as Number?)
                name("gpuSamples").value(phase.gpuSamples.toLong())
                name("failedSwaps").value(phase.retries)
                name("samples").beginArray()
                repeat(r.intervalsUs.size) {
                    beginArray()
                    for (col in 1 until STRIDE) {
                        val v = raw[offset + col]
                        if (v < 0) nullValue() else value(v.toLong())
                    }
                    endArray()
                    offset += STRIDE
                }
                endArray()
                endObject()
            }
            endArray()
            endObject()
            flush()
        }
    }

    companion object {
        const val WARMUP_MS = 2_000L
        const val SAMPLE_MS = 10_000L
        const val PHASE_MS = WARMUP_MS + SAMPLE_MS
        const val TOTAL_MS = PHASE_MS * 5
        private const val SCHEMA = "alicehub.system4.render.v2"
        private val IDS = listOf("baseline", "draw_calls", "alpha_overdraw", "texture_stream", "repeat")
        val labels = intArrayOf(R.string.bench_base, R.string.bench_draw, R.string.bench_blend,
            R.string.bench_upload, R.string.bench_repeat)
        // Mirrors the fixed workload sizes and record layout in render_test.h / render_test.c.
        private const val STRIDE = 7
        fun spriteCount(index: Int, base: Int) = if (index == 1) base * 8 else base
        fun layers(base: Int) = when (base) { 24 -> 4; 96 -> 12; else -> 24 }
        fun uploadKiB(base: Int) = when (base) { 24 -> 256; 96 -> 1024; else -> 4096 }

        @JvmStatic fun pack(height: Int, sprites: Int, config: DeveloperConfig.Config,
                            nativeMb: Long, javaMb: Long, minHz: Float, maxHz: Float,
                            renderer: String, trace: IntArray): Intent = Intent()
            .putExtra("trace", trace)
            .putExtra("recorded", System.currentTimeMillis())
            .putExtra("renderer", renderer)
            .putExtra("height", height).putExtra("sprites", sprites)
            .putExtra("targetFps", config.targetFps)
            .putExtra("options", "vsync=${config.vsyncOverride},rgba=${config.forceRgbaFbo}," +
                "debug=${config.glesDebugEnabled},shaderCache=${config.glesShaderCacheEnabled}")
            .putExtra("nativeMb", nativeMb).putExtra("javaMb", javaMb)
            .putExtra("minHz", minHz).putExtra("maxHz", maxHz)

        @JvmStatic fun fromIntent(data: Intent?): RenderBenchmark? {
            val raw = data?.getIntArrayExtra("trace") ?: return null
            if (raw.isEmpty() || raw.size > STRIDE * 10_000 || raw.size % STRIDE != 0) return null
            val height = data.getIntExtra("height", 0)
            val sprites = data.getIntExtra("sprites", 0)
            val fps = data.getIntExtra("targetFps", 0)
            val minHz = data.getFloatExtra("minHz", 0f)
            val maxHz = data.getFloatExtra("maxHz", 0f)
            val renderer = data.getStringExtra("renderer") ?: return null
            val options = data.getStringExtra("options") ?: return null
            if (height !in listOf(720, 1080, 1440) || sprites !in listOf(24, 96, 384) ||
                fps !in DeveloperConfig.TARGET_FPS_OPTIONS || !minHz.isFinite() || !maxHz.isFinite() ||
                minHz < 0 || maxHz < minHz) return null
            val phases = mutableListOf<Phase>()
            var offset = 0
            for (stage in IDS.indices) {
                val first = offset
                var retries = 0L
                while (offset < raw.size && raw[offset] == stage) {
                    if (raw[offset + 1] <= 0 || raw[offset + 2] < 0 || raw[offset + 3] < -1 ||
                        raw[offset + 4] < 0 || raw[offset + 5] < -1 || raw[offset + 6] < 0) return null
                    retries += raw[offset + 6]
                    offset += STRIDE
                }
                val count = (offset - first) / STRIDE
                fun column(i: Int) = IntArray(count) { raw[first + it * STRIDE + i] }
                val result = RenderTestResult.fromSamples(height, sprites, fps,
                    data.getLongExtra("nativeMb", 0), data.getLongExtra("javaMb", 0), maxHz, column(1))
                    ?: return null
                // Only the last swap can cross the phase boundary. Reject partial or concatenated runs.
                if (result.elapsedUs < SAMPLE_MS * 1000 ||
                    result.elapsedUs - result.intervalsUs.last() >= SAMPLE_MS * 1000) return null
                fun p95(values: IntArray) = RenderTestResult.percentileMs(values.sortedArray(), 95)
                val gpu = column(5).filter { it > 0 }.toIntArray()
                val cpu = column(3)
                phases.add(Phase(result, p95(column(2)), if (cpu.any { it < 0 }) null else p95(cpu),
                    p95(column(4)), if (gpu.size * 10 >= count * 9) p95(gpu) else null, gpu.size, retries))
            }
            if (offset != raw.size) return null
            return RenderBenchmark(data, phases, renderer, minHz, maxHz, options)
        }
    }
}
