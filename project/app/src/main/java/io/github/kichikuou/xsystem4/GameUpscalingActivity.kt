package io.github.kichikuou.xsystem4

import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.os.Bundle
import android.view.Gravity
import android.view.MenuItem
import android.view.View
import android.widget.Button
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.Switch
import android.widget.TextView
import java.io.File
import java.util.Locale

/**
 * Dedicated per-game upscaling configuration screen.
 *
 * Lets the player pick curated scene presets, switch between all 9 scaling modes, and
 * fine-tune enhancement strength, Anime4K line deblur, edge threshold / denoise floor,
 * softness blend, anti-ringing clamp, vibrance, gamma, and minimum activation scale.
 */
class GameUpscalingActivity : ThemedActivity(), GameAccentHost {
    companion object {
        const val EXTRA_GAME_PATH = "EXTRA_UPSCALE_GAME_PATH"
        const val EXTRA_GAME_ID = "EXTRA_UPSCALE_GAME_ID"
        const val EXTRA_GAME_TITLE = "EXTRA_UPSCALE_GAME_TITLE"

        private const val STATE_GAME_PATH = "STATE_UPSCALE_GAME_PATH"
        private const val STEP_VALUE = 5
    }

    private var gameDir: File? = null
    private var gameId: String? = null
    private var gameTitle: String? = null
    private var accentColor: Int = 0
    private var currentConfig: GameUpscalingConfig = GameUpscalingConfig.DEFAULT
    private var bindingUi: Boolean = false
    private var configDirty: Boolean = false
    private var isLegacySys3: Boolean = false
    private var isSys3x: Boolean = false
    private var runningSameGame: Boolean = false
    private var runningUpscalingConfig: GameUpscalingConfig? = null
    private var lastRenderedPreset: GameUpscalingPreset? = null
    private var lastRenderedBannerVisible: Boolean? = null
    private var lastRenderedBannerLive: Boolean? = null

    private val presetChips = LinkedHashMap<GameUpscalingPreset, TextView>()
    private val modeRows = LinkedHashMap<GameUpscaling, ModeRowViews>()

    private data class ModeRowViews(
        val root: LinearLayout,
        val radioDot: View,
        val title: TextView,
        val badge: TextView,
        val desc: TextView
    )

    override fun activeGameAccentColor(): Int? = accentColor.takeIf { it != 0 }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_game_upscaling)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        val rawPath = savedInstanceState?.getString(STATE_GAME_PATH)
            ?: intent.getStringExtra(EXTRA_GAME_PATH)
        gameDir = rawPath?.takeIf { it.isNotBlank() }?.let { File(AppStorage.resolveGamePath(this, it)) }
        gameId = intent.getStringExtra(EXTRA_GAME_ID)?.takeIf { it.isNotBlank() }
        gameTitle = intent.getStringExtra(EXTRA_GAME_TITLE)?.takeIf { it.isNotBlank() }
            ?: gameId?.let { GameCatalog.descriptorFor(this, it).title }
            ?: gameDir?.name

        val dir = gameDir
        if (dir == null) {
            finish()
            return
        }

        accentColor = UiKit.resolveGameAccentColor(
            context = this,
            gameId = gameId,
            gameDir = dir,
            dirName = dir.name
        )

        val screenTitle = getString(R.string.hub_upscaling)
        title = if (!gameTitle.isNullOrBlank()) "$gameTitle · $screenTitle" else screenTitle

        isLegacySys3 = GameCatalog.isLegacySystem3GameDir(dir)
        isSys3x = isLegacySys3 || GameCatalog.isSystem3xGameDir(dir)
        currentConfig = GameUpscaling.getConfig(this, dir)
        refreshRunningGameSnapshot()

        buildPresetStrip()
        buildAlgorithmList()
        bindControls()
        applyAccentChrome()
        renderState()
    }

    override fun onResume() {
        super.onResume()
        refreshRunningGameSnapshot()
        renderRunningNotice()
    }

    override fun onPause() {
        flushPendingConfig()
        super.onPause()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        gameDir?.path?.let { outState.putString(STATE_GAME_PATH, it) }
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            finish()
            return true
        }
        return super.onOptionsItemSelected(item)
    }

    private fun buildPresetStrip() {
        val container = findViewById<LinearLayout>(R.id.upscale_presets_row)
        container.removeAllViews()
        presetChips.clear()
        val padH = UiKit.dpInt(this, 14)
        val padV = UiKit.dpInt(this, 9)
        val marginEnd = UiKit.dpInt(this, 8)
        for (preset in GameUpscalingPreset.values()) {
            val chip = TextView(this).apply {
                text = getString(preset.labelRes)
                textSize = 13f
                isSingleLine = true
                setPadding(padH, padV, padH, padV)
                gravity = Gravity.CENTER
                isClickable = true
                isFocusable = true
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).also { lp ->
                    lp.marginEnd = marginEnd
                }
                setOnClickListener {
                    updateConfig(preset.config)
                }
            }
            container.addView(chip)
            presetChips[preset] = chip
        }
    }

    private fun buildAlgorithmList() {
        val card = findViewById<LinearLayout>(R.id.upscale_mode_card)
        card.clipToOutline = true
        card.removeAllViews()
        modeRows.clear()

        val padH = UiKit.dpInt(this, 16)
        val padV = UiKit.dpInt(this, 14)
        val dotSize = UiKit.dpInt(this, 20)
        val gap = UiKit.dpInt(this, 12)
        val badgeGap = UiKit.dpInt(this, 8)
        val chipPadH = UiKit.dpInt(this, 8)
        val chipPadV = UiKit.dpInt(this, 2)

        for (mode in GameUpscaling.values()) {
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(padH, padV, padH, padV)
                isClickable = true
                isFocusable = true
                background = getDrawable(R.drawable.bg_row_action)
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
            }

            val radioDot = View(this).apply {
                layoutParams = LinearLayout.LayoutParams(dotSize, dotSize).also {
                    it.marginEnd = gap
                }
            }

            val textCol = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(
                    0,
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    1f
                )
            }

            val titleRow = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }

            val titleView = TextView(this).apply {
                text = getString(mode.labelRes)
                textSize = 15f
                setTextColor(getColor(R.color.ui_text_primary))
                setTypeface(typeface, android.graphics.Typeface.BOLD)
            }

            val badgeView = TextView(this).apply {
                text = getString(mode.badgeRes)
                textSize = 11f
                isSingleLine = true
                includeFontPadding = false
                setPadding(chipPadH, chipPadV, chipPadH, chipPadV)
                setTypeface(typeface, android.graphics.Typeface.BOLD)
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).also {
                    it.marginStart = badgeGap
                }
            }

            val descView = TextView(this).apply {
                text = getString(mode.descRes)
                textSize = 12.5f
                setTextColor(getColor(R.color.ui_text_secondary))
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).also {
                    it.topMargin = UiKit.dpInt(this@GameUpscalingActivity, 4)
                }
            }

            titleRow.addView(titleView)
            titleRow.addView(badgeView)
            textCol.addView(titleRow)
            textCol.addView(descView)
            row.addView(radioDot)
            row.addView(textCol)

            row.setOnClickListener {
                if (currentConfig.mode != mode) {
                    updateConfig(GameUpscalingConfig.forMode(mode))
                }
            }

            card.addView(row)
            modeRows[mode] = ModeRowViews(row, radioDot, titleView, badgeView, descView)
        }
    }

    private fun bindControls() {
        findViewById<SeekBar>(R.id.upscale_strength_seek).setOnSeekBarChangeListener(seekListener { progress ->
            val value = (progress * STEP_VALUE).coerceIn(GameUpscaling.STRENGTH_MIN, GameUpscaling.STRENGTH_MAX)
            updateConfigFromSlider(currentConfig.copy(strength = value))
        })

        findViewById<SeekBar>(R.id.upscale_deblur_seek).setOnSeekBarChangeListener(seekListener { progress ->
            val value = (progress * STEP_VALUE).coerceIn(GameUpscaling.DEBLUR_MIN, GameUpscaling.DEBLUR_MAX)
            updateConfigFromSlider(currentConfig.copy(deblur = value))
        })

        findViewById<SeekBar>(R.id.upscale_edge_seek).setOnSeekBarChangeListener(seekListener { progress ->
            val value = (progress * STEP_VALUE).coerceIn(GameUpscaling.EDGE_THRESHOLD_MIN, GameUpscaling.EDGE_THRESHOLD_MAX)
            updateConfigFromSlider(currentConfig.copy(edgeThreshold = value))
        })

        findViewById<SeekBar>(R.id.upscale_softness_seek).setOnSeekBarChangeListener(seekListener { progress ->
            val value = (progress * STEP_VALUE).coerceIn(GameUpscaling.SOFTNESS_MIN, GameUpscaling.SOFTNESS_MAX)
            updateConfigFromSlider(currentConfig.copy(softness = value))
        })

        findViewById<Switch>(R.id.upscale_antiring_switch).setOnCheckedChangeListener { _, isChecked ->
            if (bindingUi) return@setOnCheckedChangeListener
            updateConfig(currentConfig.copy(antiRinging = isChecked))
        }

        findViewById<SeekBar>(R.id.upscale_minscale_seek).setOnSeekBarChangeListener(seekListener { progress ->
            val pct = (GameUpscaling.MIN_SCALE_MIN + progress * STEP_VALUE)
                .coerceIn(GameUpscaling.MIN_SCALE_MIN, GameUpscaling.MIN_SCALE_MAX)
            updateConfigFromSlider(currentConfig.copy(minScalePercent = pct))
        })

        findViewById<SeekBar>(R.id.upscale_vibrance_seek).setOnSeekBarChangeListener(seekListener { progress ->
            val value = (GameUpscaling.VIBRANCE_MIN + progress * STEP_VALUE)
                .coerceIn(GameUpscaling.VIBRANCE_MIN, GameUpscaling.VIBRANCE_MAX)
            updateConfigFromSlider(currentConfig.copy(vibrance = value))
        })

        findViewById<SeekBar>(R.id.upscale_gamma_seek).setOnSeekBarChangeListener(seekListener { progress ->
            val value = (GameUpscaling.GAMMA_MIN + progress * STEP_VALUE)
                .coerceIn(GameUpscaling.GAMMA_MIN, GameUpscaling.GAMMA_MAX)
            updateConfigFromSlider(currentConfig.copy(gammaPercent = value))
        })

        findViewById<Button>(R.id.btn_upscale_reset_params).setOnClickListener {
            updateConfig(GameUpscalingConfig.forMode(currentConfig.mode))
        }
        findViewById<Button>(R.id.btn_upscale_disable).setOnClickListener {
            updateConfig(GameUpscalingConfig.DEFAULT)
        }
    }

    private fun seekListener(onChange: (Int) -> Unit) = object : SeekBar.OnSeekBarChangeListener {
        override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) {
            if (bindingUi || !fromUser) return
            onChange(progress)
        }
        override fun onStartTrackingTouch(seekBar: SeekBar?) {}
        override fun onStopTrackingTouch(seekBar: SeekBar?) {
            flushPendingConfig()
        }
    }

    private fun applyAccentChrome() {
        findViewById<View>(R.id.upscale_hero_card).background = UiKit.accentCard(
            this, accentColor, R.dimen.ui_radius_card, clickable = false
        )
        val dir = gameDir
        findViewById<TextView>(R.id.upscale_game_title).text =
            gameTitle?.takeIf { it.isNotBlank() } ?: dir?.name.orEmpty()

        val engineRes = when {
            isLegacySys3 -> R.string.upscaling_engine_sys13
            isSys3x -> R.string.upscaling_engine_sys35
            else -> R.string.upscaling_engine_sys4
        }
        findViewById<TextView>(R.id.upscale_engine_info).text = getString(engineRes)

        val sectionColor = UiKit.accentOnSurface(this, accentColor)
        findViewById<TextView>(R.id.upscale_presets_header).setTextColor(sectionColor)
        findViewById<TextView>(R.id.upscale_algorithm_header).setTextColor(sectionColor)
        findViewById<TextView>(R.id.upscale_tuning_header).setTextColor(sectionColor)
        findViewById<TextView>(R.id.upscale_tone_header).setTextColor(sectionColor)

        for (id in intArrayOf(
            R.id.upscale_strength_seek,
            R.id.upscale_deblur_seek,
            R.id.upscale_edge_seek,
            R.id.upscale_softness_seek,
            R.id.upscale_minscale_seek,
            R.id.upscale_vibrance_seek,
            R.id.upscale_gamma_seek
        )) {
            UiKit.tintSeekBar(findViewById(id), accentColor)
        }
        UiKit.tintSwitch(findViewById(R.id.upscale_antiring_switch), accentColor)
        UiKit.styleTonalAccentButton(findViewById(R.id.btn_upscale_reset_params), accentColor)
        UiKit.styleTonalAccentButton(findViewById(R.id.btn_upscale_disable), accentColor)

        val banner = findViewById<TextView>(R.id.upscale_restart_banner)
        banner.setTextColor(getColor(R.color.tone_warning_fg))
        banner.background = GradientDrawable().apply {
            cornerRadius = UiKit.dp(this@GameUpscalingActivity, 10f)
            setColor(getColor(R.color.tone_warning_bg))
        }
    }

    private fun flushPendingConfig() {
        if (!configDirty) return
        configDirty = false
        gameDir?.let { GameUpscaling.setConfig(this, it, currentConfig) }
    }

    private fun updateConfig(next: GameUpscalingConfig) {
        val normalized = next.normalized()
        if (normalized == currentConfig && !configDirty) return
        currentConfig = normalized
        configDirty = false
        gameDir?.let { GameUpscaling.setConfig(this, it, currentConfig) }
        renderState()
    }

    private fun updateConfigFromSlider(next: GameUpscalingConfig) {
        val normalized = next.normalized()
        if (normalized == currentConfig) return
        currentConfig = normalized
        configDirty = true
        findViewById<TextView>(R.id.upscale_active_chip).text = currentConfig.shortStatus(this)
        renderSliderValueLabels(currentConfig)
        val matchedPreset = currentConfig.matchingPreset()
        if (matchedPreset != lastRenderedPreset) {
            lastRenderedPreset = matchedPreset
            for ((preset, chip) in presetChips) {
                styleSelectablePill(chip, selected = preset == matchedPreset)
            }
        }
        findViewById<Button>(R.id.btn_upscale_reset_params).isEnabled =
            currentConfig.mode != GameUpscaling.DEFAULT && !currentConfig.isModeDefaults()
        renderRunningNotice()
    }

    private fun renderSliderValueLabels(cfg: GameUpscalingConfig) {
        if (cfg.mode.supportsStrength) {
            findViewById<TextView>(R.id.upscale_strength_value).text = "${cfg.strength}%"
        }
        if (cfg.mode.supportsDeblur) {
            findViewById<TextView>(R.id.upscale_deblur_value).text = "${cfg.deblur}%"
        }
        if (cfg.mode.supportsEdgeThreshold) {
            findViewById<TextView>(R.id.upscale_edge_value).text = "${cfg.edgeThreshold}%"
        }
        if (cfg.mode.supportsSoftness) {
            findViewById<TextView>(R.id.upscale_softness_value).text = "${cfg.softness}%"
        }
        findViewById<TextView>(R.id.upscale_minscale_value).text =
            String.format(Locale.US, "%.2f×", cfg.minScalePercent / 100f)
        val vibSign = if (cfg.vibrance > 0) "+" else ""
        findViewById<TextView>(R.id.upscale_vibrance_value).text = "$vibSign${cfg.vibrance}%"
        findViewById<TextView>(R.id.upscale_gamma_value).text =
            String.format(Locale.US, "%.2f", cfg.gammaPercent / 100f)
    }

    private fun renderState() {
        bindingUi = true
        try {
            val cfg = currentConfig
            val activeChip = findViewById<TextView>(R.id.upscale_active_chip)
            activeChip.text = cfg.shortStatus(this)
            if (cfg.mode == GameUpscaling.DEFAULT) {
                UiKit.styleChip(activeChip, UiKit.Tone.NEUTRAL, dot = true)
            } else {
                UiKit.styleAccentChip(activeChip, accentColor, dot = true)
            }

            val matchedPreset = cfg.matchingPreset()
            lastRenderedPreset = matchedPreset
            for ((preset, chip) in presetChips) {
                styleSelectablePill(chip, selected = preset == matchedPreset)
            }

            val onAccent = UiKit.accentOnSurface(this, accentColor)
            val outline = getColor(R.color.ui_outline)
            for ((mode, views) in modeRows) {
                val selected = mode == cfg.mode
                views.radioDot.background = buildRadioIndicator(selected, onAccent, outline)
                views.title.setTextColor(if (selected) onAccent else getColor(R.color.ui_text_primary))
                if (selected) {
                    UiKit.styleAccentChip(views.badge, accentColor, dot = false)
                } else {
                    UiKit.styleChip(views.badge, UiKit.Tone.NEUTRAL, dot = false)
                }
            }

            val showTuning = cfg.mode != GameUpscaling.DEFAULT
            val vis = if (showTuning) View.VISIBLE else View.GONE
            findViewById<View>(R.id.upscale_tuning_header).visibility = vis
            findViewById<View>(R.id.upscale_tuning_card).visibility = vis
            findViewById<View>(R.id.upscale_tone_header).visibility = vis
            findViewById<View>(R.id.upscale_tone_card).visibility = vis

            if (showTuning) {
                val strengthGroup = findViewById<View>(R.id.upscale_strength_group)
                strengthGroup.visibility = if (cfg.mode.supportsStrength) View.VISIBLE else View.GONE
                if (cfg.mode.supportsStrength) {
                    findViewById<TextView>(R.id.upscale_strength_label).setText(
                        when (cfg.mode) {
                            GameUpscaling.LANCZOS, GameUpscaling.CATMULL_ROM -> R.string.upscaling_strength_lanczos_label
                            GameUpscaling.XBRZ -> R.string.upscaling_strength_xbrz_label
                            else -> R.string.upscaling_strength_label
                        }
                    )
                    findViewById<TextView>(R.id.upscale_strength_value).text = "${cfg.strength}%"
                    findViewById<SeekBar>(R.id.upscale_strength_seek).progress =
                        (cfg.strength / STEP_VALUE).coerceIn(0, 40)
                }

                val deblurGroup = findViewById<View>(R.id.upscale_deblur_group)
                deblurGroup.visibility = if (cfg.mode.supportsDeblur) View.VISIBLE else View.GONE
                if (cfg.mode.supportsDeblur) {
                    findViewById<TextView>(R.id.upscale_deblur_value).text = "${cfg.deblur}%"
                    findViewById<SeekBar>(R.id.upscale_deblur_seek).progress =
                        (cfg.deblur / STEP_VALUE).coerceIn(0, 20)
                }

                val edgeGroup = findViewById<View>(R.id.upscale_edge_group)
                edgeGroup.visibility = if (cfg.mode.supportsEdgeThreshold) View.VISIBLE else View.GONE
                if (cfg.mode.supportsEdgeThreshold) {
                    findViewById<TextView>(R.id.upscale_edge_value).text = "${cfg.edgeThreshold}%"
                    findViewById<SeekBar>(R.id.upscale_edge_seek).progress =
                        (cfg.edgeThreshold / STEP_VALUE).coerceIn(0, 20)
                }

                val softnessGroup = findViewById<View>(R.id.upscale_softness_group)
                softnessGroup.visibility = if (cfg.mode.supportsSoftness) View.VISIBLE else View.GONE
                if (cfg.mode.supportsSoftness) {
                    findViewById<TextView>(R.id.upscale_softness_label).setText(
                        if (cfg.mode == GameUpscaling.SHARP_BILINEAR) {
                            R.string.upscaling_softness_sharp_label
                        } else {
                            R.string.upscaling_softness_label
                        }
                    )
                    findViewById<TextView>(R.id.upscale_softness_value).text = "${cfg.softness}%"
                    findViewById<SeekBar>(R.id.upscale_softness_seek).progress =
                        (cfg.softness / STEP_VALUE).coerceIn(0, 20)
                }

                val antiRingGroup = findViewById<View>(R.id.upscale_antiring_group)
                antiRingGroup.visibility = if (cfg.mode.supportsAntiRinging) View.VISIBLE else View.GONE
                if (cfg.mode.supportsAntiRinging) {
                    findViewById<Switch>(R.id.upscale_antiring_switch).isChecked = cfg.antiRinging
                }

                findViewById<TextView>(R.id.upscale_minscale_value).text =
                    String.format(Locale.US, "%.2f×", cfg.minScalePercent / 100f)
                findViewById<SeekBar>(R.id.upscale_minscale_seek).progress =
                    ((cfg.minScalePercent - GameUpscaling.MIN_SCALE_MIN) / STEP_VALUE).coerceIn(0, 20)

                val vibSign = if (cfg.vibrance > 0) "+" else ""
                findViewById<TextView>(R.id.upscale_vibrance_value).text = "$vibSign${cfg.vibrance}%"
                findViewById<SeekBar>(R.id.upscale_vibrance_seek).progress =
                    ((cfg.vibrance - GameUpscaling.VIBRANCE_MIN) / STEP_VALUE).coerceIn(0, 20)

                findViewById<TextView>(R.id.upscale_gamma_value).text =
                    String.format(Locale.US, "%.2f", cfg.gammaPercent / 100f)
                findViewById<SeekBar>(R.id.upscale_gamma_seek).progress =
                    ((cfg.gammaPercent - GameUpscaling.GAMMA_MIN) / STEP_VALUE).coerceIn(0, 12)
            }

            val resetParamsBtn = findViewById<Button>(R.id.btn_upscale_reset_params)
            val disableBtn = findViewById<Button>(R.id.btn_upscale_disable)
            resetParamsBtn.isEnabled = cfg.mode != GameUpscaling.DEFAULT && !cfg.isModeDefaults()
            disableBtn.isEnabled = cfg.mode != GameUpscaling.DEFAULT

            renderRunningNotice()
        } finally {
            bindingUi = false
        }
    }

    private fun refreshRunningGameSnapshot() {
        val dir = gameDir ?: return
        val running = GameCatalog.getRunningGameState(this)
        runningSameGame = running.running && running.root == dir.path
        runningUpscalingConfig = if (runningSameGame) GameUpscalingConfig.parse(running.upscaling) else null
    }

    private fun renderRunningNotice() {
        val changed = runningSameGame && runningUpscalingConfig != currentConfig
        val liveApply = !isLegacySys3
        if (lastRenderedBannerVisible == changed && (!changed || lastRenderedBannerLive == liveApply)) {
            return
        }
        lastRenderedBannerVisible = changed
        val banner = findViewById<TextView>(R.id.upscale_restart_banner)
        if (!changed) {
            banner.visibility = View.GONE
            return
        }
        lastRenderedBannerLive = liveApply
        banner.setText(if (liveApply) R.string.upscaling_live_notice else R.string.upscaling_restart_notice)
        banner.setTextColor(getColor(if (liveApply) R.color.tone_info_fg else R.color.tone_warning_fg))
        banner.background = GradientDrawable().apply {
            cornerRadius = UiKit.dp(this@GameUpscalingActivity, 10f)
            setColor(getColor(if (liveApply) R.color.tone_info_bg else R.color.tone_warning_bg))
        }
        banner.visibility = View.VISIBLE
    }

    private fun styleSelectablePill(view: TextView, selected: Boolean) {
        val radius = UiKit.dp(this, 100f)
        val shape = GradientDrawable().apply {
            cornerRadius = radius
            if (selected) {
                setColor(accentColor)
            } else {
                setColor(UiKit.surfaceColor(this@GameUpscalingActivity))
                setStroke(UiKit.dpInt(this@GameUpscalingActivity, 1).coerceAtLeast(1), getColor(R.color.ui_outline))
            }
        }
        val fg = if (selected) UiKit.contrastOn(accentColor) else getColor(R.color.ui_text_secondary)
        val ripple = if (selected && fg == Color.WHITE) {
            getColor(R.color.ui_ripple_on_color)
        } else {
            getColor(R.color.ui_ripple)
        }
        view.background = RippleDrawable(ColorStateList.valueOf(ripple), shape, null)
        view.setTextColor(fg)
        view.isSelected = selected
    }

    private fun buildRadioIndicator(selected: Boolean, onColor: Int, outlineColor: Int): GradientDrawable {
        val stroke = UiKit.dpInt(this, if (selected) 6 else 2).coerceAtLeast(2)
        return GradientDrawable().apply {
            shape = GradientDrawable.OVAL
            setColor(if (selected) UiKit.surfaceColor(this@GameUpscalingActivity) else Color.TRANSPARENT)
            setStroke(stroke, if (selected) onColor else outlineColor)
        }
    }
}
