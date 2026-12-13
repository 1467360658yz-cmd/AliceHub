package io.github.kichikuou.xsystem4

import android.content.Intent
import android.content.res.ColorStateList
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.os.Bundle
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
        const val STATE_RESULT = "render_result"
        const val STATE_INTERRUPTED = "render_interrupted"
    }

    private var lastResult: RenderTestResult? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_render_test)
        actionBar?.setDisplayHomeAsUpEnabled(true)
        enableScrollRefresh(findViewById(R.id.render_test_scroll))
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

        savedInstanceState?.getBundle(STATE_RESULT)?.let { extras ->
            RenderTestResult.fromIntent(Intent().putExtras(extras))?.let(::showResult)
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
        if (requestCode != REQUEST_RENDER) return
        findViewById<Button>(R.id.render_test_start).isEnabled = true
        val result = if (resultCode == RESULT_OK) RenderTestResult.fromIntent(data) else null
        findViewById<View>(R.id.render_test_interrupted).visibility =
            if (result == null) View.VISIBLE else View.GONE
        if (result != null) showResult(result)
        findViewById<ScrollView>(R.id.render_test_scroll).scrollTo(0, 0)
    }

    private fun showResult(result: RenderTestResult) {
        lastResult = result
        findViewById<TextView>(R.id.render_test_profile).text = getString(
            R.string.dev_render_test_profile, result.height, result.sprites, result.targetFps
        )
        findViewById<TextView>(R.id.render_test_average).text =
            getString(R.string.dev_render_test_fps, result.averageFps)
        findViewById<TextView>(R.id.render_test_minimum).text =
            getString(R.string.dev_render_test_fps, result.minFps)
        findViewById<TextView>(R.id.render_test_percentiles).text =
            getString(R.string.dev_render_test_percentiles, result.p95Ms, result.p99Ms)
        findViewById<FrameTimeChart>(R.id.render_test_chart)
            .setSamples(result.frameTimesMs, result.targetFps)
        findViewById<TextView>(R.id.render_test_memory).text =
            getString(R.string.dev_render_test_memory, result.nativeMb, result.javaMb)
        findViewById<TextView>(R.id.render_test_refresh).apply {
            visibility = if (result.refreshHz > 0f) View.VISIBLE else View.GONE
            text = getString(R.string.dev_render_test_refresh, result.refreshHz)
        }
        findViewById<View>(R.id.render_test_preview).visibility = View.GONE
        findViewById<View>(R.id.render_test_result).visibility = View.VISIBLE
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        lastResult?.let { outState.putBundle(STATE_RESULT, it.toIntent().extras) }
        outState.putBoolean(
            STATE_INTERRUPTED, findViewById<View>(R.id.render_test_interrupted).visibility == View.VISIBLE
        )
    }
}
