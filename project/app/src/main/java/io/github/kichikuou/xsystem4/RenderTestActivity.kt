package io.github.kichikuou.xsystem4

import android.content.Intent
import android.content.res.ColorStateList
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.os.Bundle
import android.net.Uri
import android.view.ViewGroup
import android.widget.Toast
import android.view.MenuItem
import android.view.View
import android.widget.Button
import android.widget.RadioButton
import android.widget.RadioGroup
import android.widget.ScrollView
import android.widget.TextView

/** Configure the System 4 scene here. SDL and the renderer run in a separate process. */
class RenderTestActivity : ThemedActivity() {
    private companion object {
        const val REQUEST_RENDER = 1
        const val REQUEST_EXPORT = 2
        const val STATE_RESULT = "render_result"
        const val STATE_INTERRUPTED = "render_interrupted"
    }

    private var lastResult: RenderBenchmark? = null
    private var selectedPhase = 0

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_render_test)
        actionBar?.setDisplayHomeAsUpEnabled(true)
        findViewById<View>(R.id.render_test_preview).clipToOutline = true

        val resolution = bindChoices(R.id.render_test_resolution)
        val load = bindChoices(R.id.render_test_load)
        val start = findViewById<Button>(R.id.render_test_start)
        start.text = UiKit.iconLabel(this, R.drawable.ic_play_arrow, UiKit.onPrimaryColor(this), start.text)
        start.setOnClickListener { button ->
            val height = when (resolution.checkedRadioButtonId) {
                R.id.render_test_1080p -> 1080
                R.id.render_test_1440p -> 1440
                else -> 720
            }
            button.isEnabled = false
            val run = Intent(this, System4RenderActivity::class.java)
                .putExtra(System4RenderActivity.EXTRA_HEIGHT, height)
                .putExtra(System4RenderActivity.EXTRA_SPRITES, spriteCount(load))
            startActivityForResult(run, REQUEST_RENDER)
        }

        findViewById<Button>(R.id.bench_export).setOnClickListener {
            if (lastResult == null || isFinishing || isDestroyed) return@setOnClickListener
            val create = Intent(Intent.ACTION_CREATE_DOCUMENT).apply {
                type = "application/json"
                addCategory(Intent.CATEGORY_OPENABLE)
                putExtra(Intent.EXTRA_TITLE, "System4-${BuildConfig.VERSION_NAME}-${System.currentTimeMillis()}.json")
            }
            try {
                startActivityForResult(create, REQUEST_EXPORT)
            } catch (_: android.content.ActivityNotFoundException) {
                Toast.makeText(this, R.string.error_report_export_failed_toast, Toast.LENGTH_LONG).show()
            }
        }
        savedInstanceState?.getBundle(STATE_RESULT)?.let { extras ->
            RenderBenchmark.fromIntent(Intent().putExtras(extras))?.let {
                showResult(it, savedInstanceState.getInt("phase"))
            }
        }
        if (savedInstanceState?.getBoolean(STATE_INTERRUPTED) == true) {
            findViewById<View>(R.id.render_test_interrupted).visibility = View.VISIBLE
        }
    }

    private fun spriteCount(group: RadioGroup) = when (group.checkedRadioButtonId) {
        R.id.render_test_light -> 24
        R.id.render_test_stress -> 384
        else -> 96
    }

    private fun bindChoices(id: Int): RadioGroup {
        val group = findViewById<RadioGroup>(id)
        val radius = resources.getDimension(R.dimen.ui_radius_button)
        val accent = UiKit.primaryColor(this)
        val selected = UiKit.primaryToneBgColor(this)
        val surface = UiKit.surfaceVariantColor(this)
        val ripple = ColorStateList.valueOf(getColor(R.color.ui_ripple))
        fun updateSelection() {
            for (i in 0 until group.childCount) {
                val option = group.getChildAt(i) as RadioButton
                val checked = option.isChecked
                val shape = GradientDrawable().apply {
                    cornerRadius = radius
                    setColor(if (checked) selected else surface)
                    if (checked) setStroke(UiKit.dpInt(this@RenderTestActivity, 1), accent)
                }
                option.background = RippleDrawable(ripple, shape, null)
                option.setTextColor(if (checked) UiKit.primaryToneFgColor(this) else getColor(R.color.ui_text_secondary))
                option.isSelected = checked
            }
            if (id == R.id.render_test_load) {
                findViewById<TextView>(R.id.render_test_count).text =
                    getString(R.string.dev_render_test_count, spriteCount(group))
            }
        }
        group.setOnCheckedChangeListener { _, _ -> updateSelection() }
        updateSelection()
        return group
    }

    override fun onResume() {
        super.onResume()
        val config = DeveloperConfig.load(this)
        val vsync = when (config.vsyncOverride) {
            DeveloperConfig.VSYNC_ON -> R.string.dev_vsync_on
            DeveloperConfig.VSYNC_OFF -> R.string.dev_vsync_off
            else -> R.string.dev_option_auto
        }
        findViewById<TextView>(R.id.render_test_settings).text =
            getString(R.string.dev_render_test_settings, config.targetFps, getString(vsync))
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId != android.R.id.home) return super.onOptionsItemSelected(item)
        finish()
        return true
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (isFinishing || isDestroyed) return
        if (requestCode == REQUEST_EXPORT) {
            if (resultCode == RESULT_OK) data?.data?.let(::export)
            return
        }
        if (requestCode != REQUEST_RENDER) return
        findViewById<Button>(R.id.render_test_start).isEnabled = true
        val report = if (resultCode == RESULT_OK) RenderBenchmark.fromIntent(data) else null
        findViewById<View>(R.id.render_test_interrupted).visibility =
            if (report == null) View.VISIBLE else View.GONE
        if (report != null) {
            rememberComparison(report)
            showResult(report, report.worstIndex)
        }
        findViewById<ScrollView>(R.id.render_test_scroll).scrollTo(0, 0)
    }

    // Keep only the five P95 values for a matching workload. Never rotate on cancel or recreation.
    private fun rememberComparison(report: RenderBenchmark) {
        if (!report.stableDisplay) return
        val prefs = getSharedPreferences("render_baselines_v2", MODE_PRIVATE)
        val key = report.comparisonKey
        val previous = prefs.getString(key, null)?.split('|')
        if (previous != null && previous.size == report.phases.size + 1) {
            val values = previous.drop(1).mapNotNull { it.toDoubleOrNull() }
            if (values.size == report.phases.size) {
                report.data.putExtra("priorP95", values.toDoubleArray())
                report.data.putExtra("priorVersion", previous.first())
            }
        }
        val values = report.phases.joinToString("|") { it.result.p95Ms.toString() }
        prefs.edit().putString(key, BuildConfig.VERSION_NAME + "|" + values).apply()
    }

    private fun showResult(report: RenderBenchmark, selected: Int) {
        lastResult = report
        val result = report.baseline
        fun label(i: Int) = getString(RenderBenchmark.labels[i])
        findViewById<TextView>(R.id.render_test_profile).text = getString(
            R.string.dev_render_test_profile, result.height, result.sprites, result.targetFps
        )
        findViewById<TextView>(R.id.bench_summary).text = buildString {
            val worst = report.phases[report.worstIndex].result
            if (worst.lateFrames == 0) append(getString(R.string.bench_smooth))
            else append(getString(R.string.bench_worst, label(report.worstIndex), worst.latePercent))
            append("\n").append(getString(R.string.bench_drift, report.repeatDeltaMs))
            if (!report.stableDisplay) append("\n").append(getString(R.string.bench_variable))
            if (report.maxHz > 0f && result.targetFps > report.maxHz + 1f) {
                append("\n").append(getString(R.string.bench_above_display))
            }
        }
        val group = findViewById<RadioGroup>(R.id.bench_phases)
        group.setOnCheckedChangeListener(null)
        group.removeAllViews()
        for ((i, phase) in report.phases.withIndex()) {
            group.addView(RadioButton(this).apply {
                id = View.generateViewId()
                isSaveEnabled = false
                minHeight = UiKit.dpInt(context, 48)
                textSize = 14f
                text = getString(R.string.bench_row, label(i), phase.result.averageFps, phase.result.p95Ms)
            }, RadioGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        }
        group.setOnCheckedChangeListener { _, id ->
            val index = group.indexOfChild(group.findViewById<View>(id))
            if (index >= 0) showPhase(report, index)
        }
        group.check(group.getChildAt(selected.coerceIn(report.phases.indices)).id)
        findViewById<TextView>(R.id.render_test_memory).text =
            getString(R.string.dev_render_test_memory, result.nativeMb, result.javaMb)
        findViewById<TextView>(R.id.render_test_refresh).text = buildString {
            append(report.renderer)
            if (report.maxHz > 0f) append("\n").append(getString(R.string.dev_render_test_refresh,
                report.minHz, report.maxHz))
        }
        findViewById<View>(R.id.render_test_preview).visibility = View.GONE
        findViewById<View>(R.id.render_test_result).visibility = View.VISIBLE
    }

    private fun showPhase(report: RenderBenchmark, index: Int) {
        selectedPhase = index
        val phase = report.phases[index]
        val r = phase.result
        val sprites = RenderBenchmark.spriteCount(index, r.sprites)
        findViewById<TextView>(R.id.bench_workload).text = buildString {
            append(getString(RenderBenchmark.labels[index])).append(" · ")
            append(getString(R.string.bench_workload, sprites, r.intervalsUs.size, r.elapsedUs / 1e6))
            if (index == 2) append(getString(R.string.bench_layers, RenderBenchmark.layers(sprites)))
            if (index == 3) append(getString(R.string.bench_bytes, RenderBenchmark.uploadKiB(sprites)))
        }
        findViewById<TextView>(R.id.render_test_average).text = getString(R.string.dev_render_test_fps, r.averageFps)
        findViewById<TextView>(R.id.render_test_minimum).text = getString(R.string.dev_render_test_fps, r.low1Fps)
        findViewById<TextView>(R.id.render_test_percentiles).text =
            getString(R.string.dev_render_test_percentiles, r.p95Ms, r.p99Ms)
        findViewById<FrameTimeChart>(R.id.render_test_chart).setSamples(r.frameTimesMs, r.targetFps)
        findViewById<TextView>(R.id.bench_detail).text = buildString {
            append(getString(R.string.bench_tail, r.p50Ms, r.maxMs, r.minFps))
            append("\n").append(getString(R.string.bench_late, 1500.0 / r.targetFps, r.lateFrames, r.latePercent, r.stalls))
            append("\n").append(getString(R.string.bench_draw_cost, phase.drawP95, phase.swapP95))
            phase.cpuP95?.let { append("\n").append(getString(R.string.bench_cpu, it)) }
            append("\n").append(phase.gpuP95?.let { getString(R.string.bench_gpu, it, phase.gpuSamples) }
                ?: getString(R.string.bench_no_gpu))
            if (phase.retries > 0) append("\n").append(getString(R.string.bench_retries, phase.retries))
            report.data.getDoubleArrayExtra("priorP95")?.getOrNull(index)?.let { prior ->
                append("\n").append(getString(R.string.bench_compare,
                    report.data.getStringExtra("priorVersion"), prior, r.p95Ms - prior))
            }
        }
    }

    private fun export(uri: Uri) {
        val report = lastResult ?: return
        val button = findViewById<Button>(R.id.bench_export)
        button.isEnabled = false
        val resolver = applicationContext.contentResolver
        Thread({
            val ok = runCatching {
                AppStorage.openTruncatingOutputStream(resolver, uri)?.bufferedWriter()?.use {
                    report.writeJson(it)
                } ?: error("Cannot open document")
            }.isSuccess
            runOnUiThread {
                if (!isFinishing && !isDestroyed) {
                    button.isEnabled = true
                    Toast.makeText(this, if (ok) R.string.bench_saved else R.string.error_report_export_failed_toast,
                        Toast.LENGTH_LONG).show()
                }
            }
        }, "System 4 benchmark export").start()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        lastResult?.let { outState.putBundle(STATE_RESULT, it.data.extras) }
        outState.putInt("phase", selectedPhase)
        outState.putBoolean(
            STATE_INTERRUPTED, findViewById<View>(R.id.render_test_interrupted).visibility == View.VISIBLE
        )
    }
}
