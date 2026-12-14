package io.github.kichikuou.xsystem4

import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.os.Bundle
import android.view.Gravity
import android.view.MenuItem
import android.view.MotionEvent
import android.view.View
import android.view.ViewOutlineProvider
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.Switch
import android.widget.TextView
import java.io.File
import java.util.Locale
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Dedicated per-game upscaling configuration screen.
 *
 * Lets the player compare algorithms in real time via a split-screen preview, pick curated
 * scene presets, switch between the 5 supported scaling filters, and fine-tune enhancement
 * strength, Anime4K line deblur, anti-ringing clamp, and minimum activation scale threshold.
 */
class GameUpscalingActivity : ThemedActivity(), GameAccentHost {
    companion object {
        const val EXTRA_GAME_PATH = "EXTRA_UPSCALE_GAME_PATH"
        const val EXTRA_GAME_ID = "EXTRA_UPSCALE_GAME_ID"
        const val EXTRA_GAME_TITLE = "EXTRA_UPSCALE_GAME_TITLE"

        private const val STATE_GAME_PATH = "STATE_UPSCALE_GAME_PATH"
        private const val STATE_ZOOM = "STATE_UPSCALE_ZOOM"
        private const val STEP_VALUE = 5
    }

    private var gameDir: File? = null
    private var gameId: String? = null
    private var gameTitle: String? = null
    private var accentColor: Int = 0
    private var currentConfig: GameUpscalingConfig = GameUpscalingConfig.DEFAULT
    private var previewZoom: Int = 3
    private var bindingUi: Boolean = false

    private lateinit var previewView: UpscalePreviewView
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
        previewZoom = savedInstanceState?.getInt(STATE_ZOOM, 3)?.coerceIn(2, 4) ?: 3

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

        currentConfig = GameUpscaling.getConfig(this, dir)

        setupPreview()
        buildPresetStrip()
        buildAlgorithmList()
        bindControls()
        applyAccentChrome()
        renderState()
    }

    override fun onResume() {
        super.onResume()
        renderRunningNotice()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        gameDir?.path?.let { outState.putString(STATE_GAME_PATH, it) }
        outState.putInt(STATE_ZOOM, previewZoom)
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            finish()
            return true
        }
        return super.onOptionsItemSelected(item)
    }

    private fun setupPreview() {
        val host = findViewById<FrameLayout>(R.id.upscale_preview_host)
        previewView = UpscalePreviewView(this).apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
            outlineProvider = object : ViewOutlineProvider() {
                override fun getOutline(view: View, outline: android.graphics.Outline) {
                    outline.setRoundRect(0, 0, view.width, view.height, UiKit.dp(context, 12f))
                }
            }
            clipToOutline = true
        }
        host.addView(previewView)

        val zoomMap = listOf(
            2 to findViewById<TextView>(R.id.upscale_zoom_2x),
            3 to findViewById<TextView>(R.id.upscale_zoom_3x),
            4 to findViewById<TextView>(R.id.upscale_zoom_4x)
        )
        for ((factor, chip) in zoomMap) {
            chip.setOnClickListener {
                if (previewZoom != factor) {
                    previewZoom = factor
                    updateZoomChips()
                    previewView.setConfig(currentConfig, previewZoom, accentColor)
                }
            }
        }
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
        val strengthSeek = findViewById<SeekBar>(R.id.upscale_strength_seek)
        strengthSeek.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) {
                if (bindingUi || !fromUser) return
                val value = (progress * STEP_VALUE).coerceIn(GameUpscaling.STRENGTH_MIN, GameUpscaling.STRENGTH_MAX)
                updateConfig(currentConfig.copy(strength = value))
            }
            override fun onStartTrackingTouch(seekBar: SeekBar?) {}
            override fun onStopTrackingTouch(seekBar: SeekBar?) {}
        })

        val deblurSeek = findViewById<SeekBar>(R.id.upscale_deblur_seek)
        deblurSeek.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) {
                if (bindingUi || !fromUser) return
                val value = (progress * STEP_VALUE).coerceIn(GameUpscaling.DEBLUR_MIN, GameUpscaling.DEBLUR_MAX)
                updateConfig(currentConfig.copy(deblur = value))
            }
            override fun onStartTrackingTouch(seekBar: SeekBar?) {}
            override fun onStopTrackingTouch(seekBar: SeekBar?) {}
        })

        val antiRingSwitch = findViewById<Switch>(R.id.upscale_antiring_switch)
        antiRingSwitch.setOnCheckedChangeListener { _, isChecked ->
            if (bindingUi) return@setOnCheckedChangeListener
            updateConfig(currentConfig.copy(antiRinging = isChecked))
        }

        val minScaleSeek = findViewById<SeekBar>(R.id.upscale_minscale_seek)
        minScaleSeek.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) {
                if (bindingUi || !fromUser) return
                val pct = (GameUpscaling.MIN_SCALE_MIN + progress * STEP_VALUE)
                    .coerceIn(GameUpscaling.MIN_SCALE_MIN, GameUpscaling.MIN_SCALE_MAX)
                updateConfig(currentConfig.copy(minScalePercent = pct))
            }
            override fun onStartTrackingTouch(seekBar: SeekBar?) {}
            override fun onStopTrackingTouch(seekBar: SeekBar?) {}
        })

        findViewById<Button>(R.id.btn_upscale_reset_params).setOnClickListener {
            updateConfig(GameUpscalingConfig.forMode(currentConfig.mode))
        }
        findViewById<Button>(R.id.btn_upscale_disable).setOnClickListener {
            updateConfig(GameUpscalingConfig.DEFAULT)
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
            dir != null && GameCatalog.isLegacySystem3GameDir(dir) -> R.string.upscaling_engine_sys13
            dir != null && GameCatalog.isSystem3xGameDir(dir) -> R.string.upscaling_engine_sys35
            else -> R.string.upscaling_engine_sys4
        }
        findViewById<TextView>(R.id.upscale_engine_info).text = getString(engineRes)

        val sectionColor = UiKit.accentOnSurface(this, accentColor)
        findViewById<TextView>(R.id.upscale_presets_header).setTextColor(sectionColor)
        findViewById<TextView>(R.id.upscale_algorithm_header).setTextColor(sectionColor)
        findViewById<TextView>(R.id.upscale_tuning_header).setTextColor(sectionColor)

        UiKit.tintSeekBar(findViewById(R.id.upscale_strength_seek), accentColor)
        UiKit.tintSeekBar(findViewById(R.id.upscale_deblur_seek), accentColor)
        UiKit.tintSeekBar(findViewById(R.id.upscale_minscale_seek), accentColor)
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

    private fun updateConfig(next: GameUpscalingConfig) {
        val normalized = next.normalized()
        if (normalized == currentConfig) return
        currentConfig = normalized
        gameDir?.let { GameUpscaling.setConfig(this, it, currentConfig) }
        renderState()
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

            updateZoomChips()
            previewView.setConfig(cfg, previewZoom, accentColor)

            val matchedPreset = cfg.matchingPreset()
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
            findViewById<View>(R.id.upscale_tuning_header).visibility = if (showTuning) View.VISIBLE else View.GONE
            findViewById<View>(R.id.upscale_tuning_card).visibility = if (showTuning) View.VISIBLE else View.GONE

            if (showTuning) {
                val strengthGroup = findViewById<View>(R.id.upscale_strength_group)
                strengthGroup.visibility = if (cfg.mode.supportsStrength) View.VISIBLE else View.GONE
                if (cfg.mode.supportsStrength) {
                    findViewById<TextView>(R.id.upscale_strength_label).setText(
                        if (cfg.mode == GameUpscaling.LANCZOS) {
                            R.string.upscaling_strength_lanczos_label
                        } else {
                            R.string.upscaling_strength_label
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

                val antiRingGroup = findViewById<View>(R.id.upscale_antiring_group)
                antiRingGroup.visibility = if (cfg.mode.supportsAntiRinging) View.VISIBLE else View.GONE
                if (cfg.mode.supportsAntiRinging) {
                    findViewById<Switch>(R.id.upscale_antiring_switch).isChecked = cfg.antiRinging
                }

                findViewById<TextView>(R.id.upscale_minscale_value).text =
                    String.format(Locale.US, "%.2f×", cfg.minScalePercent / 100f)
                findViewById<SeekBar>(R.id.upscale_minscale_seek).progress =
                    ((cfg.minScalePercent - GameUpscaling.MIN_SCALE_MIN) / STEP_VALUE).coerceIn(0, 20)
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

    private fun renderRunningNotice() {
        val dir = gameDir ?: return
        val running = GameCatalog.getRunningGameState(this)
        val sameRunning = running.running && running.root == dir.path
        val changed = sameRunning && GameUpscalingConfig.parse(running.upscaling) != currentConfig
        findViewById<View>(R.id.upscale_restart_banner).visibility =
            if (changed) View.VISIBLE else View.GONE
    }

    private fun updateZoomChips() {
        styleSelectablePill(findViewById(R.id.upscale_zoom_2x), selected = previewZoom == 2)
        styleSelectablePill(findViewById(R.id.upscale_zoom_3x), selected = previewZoom == 3)
        styleSelectablePill(findViewById(R.id.upscale_zoom_4x), selected = previewZoom == 4)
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

/**
 * Interactive real-time before/after comparison view that runs CPU mirrors of the exact
 * upscaling kernels (bilinear, Anime4K DoG + deblur + anti-ringing, FidelityFX CAS,
 * 4x4 Lanczos-2 with anti-ringing + post-sharpening, and nearest-neighbor) on a synthetic
 * anime sprite + dialogue kanji test tile.
 */
internal class UpscalePreviewView(context: Context) : View(context) {
    private val srcW = 48
    private val srcH = 26
    private val sourcePixels: IntArray = buildSampleTile(srcW, srcH)

    private var config: GameUpscalingConfig = GameUpscalingConfig.DEFAULT
    private var zoom: Int = 3
    private var accentColor: Int = Color.BLUE
    private var splitFraction: Float = 0.5f

    private var baseBitmap: Bitmap? = null
    private var upscaledBitmap: Bitmap? = null

    private val bitmapPaint = Paint(Paint.DITHER_FLAG).apply { isFilterBitmap = false }
    private val linePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        strokeWidth = UiKit.dp(context, 2f)
    }
    private val pillBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xAA10141C.toInt() }
    private val pillTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        textSize = UiKit.dp(context, 11f)
        isFakeBoldText = true
    }
    private val handleBgPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val handleStrokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = UiKit.dp(context, 1.5f)
        color = Color.WHITE
    }
    private val handleGlyphPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = UiKit.dp(context, 11f)
        textAlign = Paint.Align.CENTER
        isFakeBoldText = true
    }

    private val srcRect = Rect()
    private val dstRect = RectF()
    private val pillRect = RectF()

    fun setConfig(cfg: GameUpscalingConfig, zoomFactor: Int, accent: Int) {
        val normalized = cfg.normalized()
        val clampedZoom = zoomFactor.coerceIn(2, 4)
        val needsRebuild = baseBitmap == null ||
            upscaledBitmap == null ||
            config != normalized ||
            zoom != clampedZoom
        config = normalized
        zoom = clampedZoom
        accentColor = accent
        if (needsRebuild) {
            rebuildBitmaps()
        }
        invalidate()
    }

    private fun rebuildBitmaps() {
        val outW = srcW * zoom
        val outH = srcH * zoom
        val basePixels = renderBilinear(sourcePixels, srcW, srcH, outW, outH)
        val filteredPixels = when (config.mode) {
            GameUpscaling.DEFAULT -> basePixels
            GameUpscaling.NEAREST -> renderNearest(sourcePixels, srcW, srcH, outW, outH)
            GameUpscaling.LANCZOS -> renderLanczos(
                sourcePixels, srcW, srcH, outW, outH,
                strength = config.strength / 100f,
                antiRinging = config.antiRinging
            )
            GameUpscaling.CAS -> renderCas(
                basePixels, outW, outH, zoom,
                strength = config.strength / 100f
            )
            GameUpscaling.ANIME4K -> renderAnime4k(
                basePixels, outW, outH,
                strength = config.strength / 100f,
                deblur = config.deblur / 100f,
                antiRinging = config.antiRinging
            )
        }

        baseBitmap?.recycle()
        upscaledBitmap?.recycle()
        baseBitmap = createBitmapSafe(basePixels, outW, outH)
        upscaledBitmap = if (filteredPixels === basePixels) {
            createBitmapSafe(basePixels, outW, outH)
        } else {
            createBitmapSafe(filteredPixels, outW, outH)
        }
    }

    private fun createBitmapSafe(pixels: IntArray, w: Int, h: Int): Bitmap? {
        return try {
            Bitmap.createBitmap(pixels, w, h, Bitmap.Config.ARGB_8888)
        } catch (_: Throwable) {
            null
        }
    }

    override fun onDetachedFromWindow() {
        baseBitmap?.recycle()
        baseBitmap = null
        upscaledBitmap?.recycle()
        upscaledBitmap = null
        super.onDetachedFromWindow()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (config.mode == GameUpscaling.DEFAULT || width <= 0) {
            return super.onTouchEvent(event)
        }
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_MOVE -> {
                parent?.requestDisallowInterceptTouchEvent(true)
                splitFraction = (event.x / width.toFloat()).coerceIn(0.08f, 0.92f)
                invalidate()
                return true
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                parent?.requestDisallowInterceptTouchEvent(false)
                return true
            }
        }
        return super.onTouchEvent(event)
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 0f || h <= 0f) return

        val base = baseBitmap
        val up = upscaledBitmap
        if (base == null || up == null) {
            canvas.drawColor(0xFF1A1E28.toInt())
            return
        }

        srcRect.set(0, 0, base.width, base.height)
        dstRect.set(0f, 0f, w, h)

        if (config.mode == GameUpscaling.DEFAULT) {
            canvas.drawBitmap(base, srcRect, dstRect, bitmapPaint)
            drawLabelPill(canvas, context.getString(R.string.upscaling_preview_inactive), leftAlign = true)
            return
        }

        val splitX = (w * splitFraction).coerceIn(w * 0.08f, w * 0.92f)

        canvas.save()
        canvas.clipRect(0f, 0f, splitX, h)
        canvas.drawBitmap(base, srcRect, dstRect, bitmapPaint)
        canvas.restore()

        canvas.save()
        canvas.clipRect(splitX, 0f, w, h)
        canvas.drawBitmap(up, srcRect, dstRect, bitmapPaint)
        canvas.restore()

        // Vertical divider line and draggable accent handle
        canvas.drawLine(splitX, 0f, splitX, h, linePaint)
        val r = UiKit.dp(context, 13f)
        val cy = h * 0.5f
        handleBgPaint.color = accentColor
        canvas.drawCircle(splitX, cy, r, handleBgPaint)
        canvas.drawCircle(splitX, cy, r, handleStrokePaint)
        handleGlyphPaint.color = UiKit.contrastOn(accentColor)
        val textOffset = (handleGlyphPaint.descent() + handleGlyphPaint.ascent()) * 0.5f
        canvas.drawText("⇄", splitX, cy - textOffset, handleGlyphPaint)

        drawLabelPill(canvas, context.getString(R.string.upscaling_preview_original), leftAlign = true)
        drawLabelPill(canvas, config.shortStatus(context), leftAlign = false)
    }

    private fun drawLabelPill(canvas: Canvas, text: String, leftAlign: Boolean) {
        val padH = UiKit.dp(context, 8f)
        val padV = UiKit.dp(context, 4f)
        val margin = UiKit.dp(context, 8f)
        val tw = pillTextPaint.measureText(text)
        val fm = pillTextPaint.fontMetrics
        val th = fm.descent - fm.ascent
        val pillW = tw + padH * 2f
        val pillH = th + padV * 2f
        val left = if (leftAlign) margin else (width - margin - pillW).coerceAtLeast(margin)
        val top = margin
        pillRect.set(left, top, left + pillW, top + pillH)
        canvas.drawRoundRect(pillRect, pillH * 0.5f, pillH * 0.5f, pillBgPaint)
        canvas.drawText(text, left + padH, top + padV - fm.ascent, pillTextPaint)
    }

    companion object {
        private fun clampByte(v: Float): Int = v.roundToInt().coerceIn(0, 255)

        private fun packRgb(r: Int, g: Int, b: Int): Int =
            (0xFF shl 24) or (r.coerceIn(0, 255) shl 16) or (g.coerceIn(0, 255) shl 8) or b.coerceIn(0, 255)

        private fun luma(argb: Int): Float {
            val r = ((argb ushr 16) and 0xFF) / 255f
            val g = ((argb ushr 8) and 0xFF) / 255f
            val b = (argb and 0xFF) / 255f
            return 0.299f * r + 0.587f * g + 0.114f * b
        }

        /** Builds a miniature cel-shaded anime + kanji stroke pattern that makes filter differences clear. */
        private fun buildSampleTile(w: Int, h: Int): IntArray {
            val out = IntArray(w * h)
            for (y in 0 until h) {
                for (x in 0 until w) {
                    val t = y.toFloat() / (h - 1).coerceAtLeast(1)
                    // Soft anime sky gradient
                    var r = (46 + 150 * t).roundToInt()
                    var g = (84 + 125 * t).roundToInt()
                    var b = (176 + 65 * t).roundToInt()

                    // Diagonal golden ribbon / hair curve with crisp dark anime outline
                    val dx = x - 14.5f
                    val dy = y - 13.5f
                    val dist = sqrt(dx * dx + dy * dy)
                    if (dist <= 10.6f) {
                        if (dist >= 9.1f) {
                            r = 28; g = 24; b = 38
                        } else if (x - y > 4) {
                            // Cel-shaded highlight band
                            r = 255; g = 214; b = 122
                        } else {
                            // Warm anime hair / scarf fill
                            r = 226; g = 88; b = 112
                        }
                    }

                    // Crisp dark dialogue panel on the right half with crisp white stroke glyph
                    if (x in 25..45 && y in 4..21) {
                        if (x == 25 || x == 45 || y == 4 || y == 21) {
                            r = 236; g = 240; b = 250
                        } else {
                            r = 22; g = 26; b = 40
                        }
                    }

                    // Diagonal & cross strokes inside the dialogue box (simulates crisp CJK text)
                    val inBox = x in 28..42 && y in 7..18
                    if (inBox) {
                        val isCross = (y == 10 && x in 29..41) || (x == 35 && y in 7..18)
                        val isDiagLeft = abs((x - 35) + (y - 11)) <= 0 && y in 11..17
                        val isDiagRight = abs((x - 35) - (y - 11)) <= 0 && y in 11..17
                        val isTopDot = (x == 31 && y == 8) || (x == 39 && y == 8)
                        if (isCross || isDiagLeft || isDiagRight || isTopDot) {
                            r = 248; g = 250; b = 255
                        }
                    }

                    out[y * w + x] = packRgb(r, g, b)
                }
            }
            return out
        }

        private fun sampleClamped(src: IntArray, w: Int, h: Int, x: Int, y: Int): Int {
            val cx = x.coerceIn(0, w - 1)
            val cy = y.coerceIn(0, h - 1)
            return src[cy * w + cx]
        }

        private fun renderNearest(src: IntArray, sw: Int, sh: Int, dw: Int, dh: Int): IntArray {
            val out = IntArray(dw * dh)
            for (y in 0 until dh) {
                val sy = (y * sh / dh).coerceIn(0, sh - 1)
                for (x in 0 until dw) {
                    val sx = (x * sw / dw).coerceIn(0, sw - 1)
                    out[y * dw + x] = src[sy * sw + sx]
                }
            }
            return out
        }

        private fun renderBilinear(src: IntArray, sw: Int, sh: Int, dw: Int, dh: Int): IntArray {
            val out = IntArray(dw * dh)
            for (y in 0 until dh) {
                val gy = ((y + 0.5f) * sh / dh) - 0.5f
                val y0 = floor(gy).toInt()
                val fy = gy - y0
                for (x in 0 until dw) {
                    val gx = ((x + 0.5f) * sw / dw) - 0.5f
                    val x0 = floor(gx).toInt()
                    val fx = gx - x0
                    val c00 = sampleClamped(src, sw, sh, x0, y0)
                    val c10 = sampleClamped(src, sw, sh, x0 + 1, y0)
                    val c01 = sampleClamped(src, sw, sh, x0, y0 + 1)
                    val c11 = sampleClamped(src, sw, sh, x0 + 1, y0 + 1)
                    val r = bilerp((c00 ushr 16) and 0xFF, (c10 ushr 16) and 0xFF, (c01 ushr 16) and 0xFF, (c11 ushr 16) and 0xFF, fx, fy)
                    val g = bilerp((c00 ushr 8) and 0xFF, (c10 ushr 8) and 0xFF, (c01 ushr 8) and 0xFF, (c11 ushr 8) and 0xFF, fx, fy)
                    val b = bilerp(c00 and 0xFF, c10 and 0xFF, c01 and 0xFF, c11 and 0xFF, fx, fy)
                    out[y * dw + x] = packRgb(clampByte(r), clampByte(g), clampByte(b))
                }
            }
            return out
        }

        private fun bilerp(c00: Int, c10: Int, c01: Int, c11: Int, fx: Float, fy: Float): Float {
            val top = c00 + (c10 - c00) * fx
            val bot = c01 + (c11 - c01) * fx
            return top + (bot - top) * fy
        }

        private fun lanczos2(x: Float): Float {
            val ax = abs(x)
            if (ax < 1e-4f) return 1f
            if (ax >= 2f) return 0f
            val pix = (PI * ax).toFloat()
            return (sin(pix) / pix) * (sin(pix * 0.5f) / (pix * 0.5f))
        }

        private fun renderLanczos(
            src: IntArray,
            sw: Int,
            sh: Int,
            dw: Int,
            dh: Int,
            strength: Float,
            antiRinging: Boolean
        ): IntArray {
            val out = IntArray(dw * dh)
            val wx = FloatArray(4)
            val wy = FloatArray(4)
            for (y in 0 until dh) {
                val gy = ((y + 0.5f) * sh / dh) - 0.5f
                val oy = floor(gy).toInt() - 1
                val fy = gy - floor(gy)
                var sy = 0f
                for (k in 0 until 4) {
                    val w = lanczos2(fy + 1f - k)
                    wy[k] = w
                    sy += w
                }
                for (k in 0 until 4) wy[k] /= sy

                for (x in 0 until dw) {
                    val gx = ((x + 0.5f) * sw / dw) - 0.5f
                    val ox = floor(gx).toInt() - 1
                    val fx = gx - floor(gx)
                    var sx = 0f
                    for (k in 0 until 4) {
                        val w = lanczos2(fx + 1f - k)
                        wx[k] = w
                        sx += w
                    }
                    for (k in 0 until 4) wx[k] /= sx

                    var r = 0f; var g = 0f; var b = 0f
                    var minR = 255f; var minG = 255f; var minB = 255f
                    var maxR = 0f; var maxG = 0f; var maxB = 0f
                    var avgR = 0f; var avgG = 0f; var avgB = 0f
                    for (ky in 0 until 4) {
                        val wyv = wy[ky]
                        for (kx in 0 until 4) {
                            val px = sampleClamped(src, sw, sh, ox + kx, oy + ky)
                            val pr = ((px ushr 16) and 0xFF).toFloat()
                            val pg = ((px ushr 8) and 0xFF).toFloat()
                            val pb = (px and 0xFF).toFloat()
                            if ((kx == 1 || kx == 2) && (ky == 1 || ky == 2)) {
                                minR = min(minR, pr); maxR = max(maxR, pr); avgR += pr * 0.25f
                                minG = min(minG, pg); maxG = max(maxG, pg); avgG += pg * 0.25f
                                minB = min(minB, pb); maxB = max(maxB, pb); avgB += pb * 0.25f
                            }
                            val w = wx[kx] * wyv
                            r += pr * w; g += pg * w; b += pb * w
                        }
                    }
                    if (strength > 0.001f) {
                        r += strength * 0.45f * (r - avgR)
                        g += strength * 0.45f * (g - avgG)
                        b += strength * 0.45f * (b - avgB)
                    }
                    if (antiRinging) {
                        r = r.coerceIn(minR, maxR)
                        g = g.coerceIn(minG, maxG)
                        b = b.coerceIn(minB, maxB)
                    }
                    out[y * dw + x] = packRgb(clampByte(r), clampByte(g), clampByte(b))
                }
            }
            return out
        }

        private fun renderCas(base: IntArray, w: Int, h: Int, step: Int, strength: Float): IntArray {
            val out = IntArray(w * h)
            val peak = -0.20f * (strength * 0.5f).coerceIn(0f, 1f)
            val d = step.coerceAtLeast(1)
            for (y in 0 until h) {
                for (x in 0 until w) {
                    val c = base[y * w + x]
                    val n = sampleClamped(base, w, h, x, y - d)
                    val s = sampleClamped(base, w, h, x, y + d)
                    val l = sampleClamped(base, w, h, x - d, y)
                    val r = sampleClamped(base, w, h, x + d, y)
                    val or = casChannel((c ushr 16) and 0xFF, (n ushr 16) and 0xFF, (s ushr 16) and 0xFF, (l ushr 16) and 0xFF, (r ushr 16) and 0xFF, peak)
                    val og = casChannel((c ushr 8) and 0xFF, (n ushr 8) and 0xFF, (s ushr 8) and 0xFF, (l ushr 8) and 0xFF, (r ushr 8) and 0xFF, peak)
                    val ob = casChannel(c and 0xFF, n and 0xFF, s and 0xFF, l and 0xFF, r and 0xFF, peak)
                    out[y * w + x] = packRgb(or, og, ob)
                }
            }
            return out
        }

        private fun casChannel(ci: Int, ni: Int, si: Int, li: Int, ri: Int, peak: Float): Int {
            val c = ci / 255f; val n = ni / 255f; val s = si / 255f; val l = li / 255f; val r = ri / 255f
            val mn = min(c, min(min(n, s), min(l, r)))
            val mx = max(c, max(max(n, s), max(l, r)))
            val amp = sqrt((min(mn, 1f - mx) / max(mx, 0.0001f)).coerceIn(0f, 1f))
            val w = amp * peak
            val v = (c + (n + s + l + r) * w) / (1f + 4f * w)
            return clampByte(v * 255f)
        }

        private fun renderAnime4k(
            base: IntArray,
            w: Int,
            h: Int,
            strength: Float,
            deblur: Float,
            antiRinging: Boolean
        ): IntArray {
            val n = w * h
            val lum = FloatArray(n) { luma(base[it]) }
            val hGauss = FloatArray(n)
            val hMin = FloatArray(n)
            val hMax = FloatArray(n)

            for (y in 0 until h) {
                val row = y * w
                for (x in 0 until w) {
                    val l = lum[row + (x - 1).coerceAtLeast(0)]
                    val c = lum[row + x]
                    val r = lum[row + (x + 1).coerceAtMost(w - 1)]
                    hGauss[row + x] = 0.25f * l + 0.5f * c + 0.25f * r
                    hMin[row + x] = min(c, min(l, r))
                    hMax[row + x] = max(c, max(l, r))
                }
            }

            val out = IntArray(n)
            for (y in 0 until h) {
                val y0 = (y - 1).coerceAtLeast(0) * w
                val y1 = y * w
                val y2 = (y + 1).coerceAtMost(h - 1) * w
                for (x in 0 until w) {
                    val idx = y1 + x
                    val g = 0.25f * hGauss[y0 + x] + 0.5f * hGauss[idx] + 0.25f * hGauss[y2 + x]
                    val mn = min(hMin[idx], min(hMin[y0 + x], hMin[y2 + x]))
                    val mx = max(hMax[idx], max(hMax[y0 + x], hMax[y2 + x]))
                    val yVal = lum[idx]
                    var enhanced = yVal + strength * (yVal - g)
                    if (deblur > 0.001f) {
                        val span = (mx - mn).coerceAtLeast(0.0001f)
                        val mid = 0.5f * (mn + mx)
                        val t = ((span - 0.03f) / 0.13f).coerceIn(0f, 1f)
                        val edgeWeight = t * t * (3f - 2f * t)
                        val target = if (enhanced < mid) mn else mx
                        enhanced += (target - enhanced) * (deblur * 0.45f * edgeWeight)
                    }
                    val finalY = if (antiRinging) enhanced.coerceIn(mn, mx) else enhanced.coerceIn(0f, 1f)
                    val delta = (finalY - yVal) * 255f
                    val px = base[idx]
                    val r = clampByte(((px ushr 16) and 0xFF) + delta)
                    val gr = clampByte(((px ushr 8) and 0xFF) + delta)
                    val b = clampByte((px and 0xFF) + delta)
                    out[idx] = packRgb(r, gr, b)
                }
            }
            return out
        }
    }
}
