package io.github.kichikuou.xsystem4

import android.app.AlertDialog
import android.os.Bundle
import android.text.method.HideReturnsTransformationMethod
import android.text.method.PasswordTransformationMethod
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.Switch
import android.widget.TextView
import android.widget.Toast
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Per-game AI machine translation settings screen opened from [GameHubActivity].
 *
 * API credentials and overlay visual preferences are shared globally across games so
 * players only configure their endpoint once, while enabling/disabling, source language,
 * glossary, custom prompt, and the local translation cache are scoped per game.
 */
class AiTranslateSettingsActivity : ThemedActivity(), GameAccentHost {
    companion object {
        const val EXTRA_GAME_KEY = "EXTRA_AI_GAME_KEY"
        const val EXTRA_GAME_ID = "EXTRA_AI_GAME_ID"
        const val EXTRA_GAME_TITLE = "EXTRA_AI_GAME_TITLE"
        private const val STATE_GAME_KEY = "STATE_AI_GAME_KEY"
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)

    private var gameKey: String = ""
    private var accentColor: Int? = null
    private var globalConfig: AiTranslateConfig.GlobalConfig = AiTranslateConfig.GlobalConfig()
    private var selectedDisplayMode: String = AiTranslateConfig.MODE_OVERLAY
    private var selectedTargetLang: String = AiTranslateConfig.DEFAULT_TARGET_LANG
    private var selectedSourceLang: String = AiTranslateConfig.SOURCE_AUTO
    private var apiKeyVisible = false
    private var testInFlight = false
    private var activeTestCancel: OpenAiTranslateClient.CancelHandle? = null

    private lateinit var switchEnabled: Switch
    private lateinit var headerSummary: TextView
    private lateinit var btnModeOverlay: Button
    private lateinit var btnModeInject: Button
    private lateinit var modeHintView: TextView
    private lateinit var overlayCard: View
    private lateinit var btnTestConnection: Button
    private lateinit var btnClearCache: Button
    private lateinit var testResultView: TextView
    private lateinit var inputBaseUrl: EditText
    private lateinit var inputApiKey: EditText
    private lateinit var btnToggleKey: Button
    private lateinit var inputModel: EditText
    private lateinit var btnTargetLang: Button
    private lateinit var btnSourceLang: Button
    private lateinit var labelContextTurns: TextView
    private lateinit var seekContextTurns: SeekBar
    private lateinit var labelPrefetch: TextView
    private lateinit var seekPrefetch: SeekBar
    private lateinit var labelTimeout: TextView
    private lateinit var seekTimeout: SeekBar
    private lateinit var inputGlossary: EditText
    private lateinit var inputCustomPrompt: EditText
    private lateinit var switchShowOriginal: Switch
    private lateinit var labelFontSize: TextView
    private lateinit var seekFontSize: SeekBar
    private lateinit var labelAlpha: TextView
    private lateinit var seekAlpha: SeekBar
    private lateinit var btnSave: Button

    override fun activeGameAccentColor(): Int? = accentColor

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_ai_translate_settings)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        val gameId = intent.getStringExtra(EXTRA_GAME_ID)?.takeIf { it.isNotBlank() }
        gameKey = intent.getStringExtra(EXTRA_GAME_KEY)?.takeIf { it.isNotBlank() }
            ?: savedInstanceState?.getString(STATE_GAME_KEY)?.takeIf { it.isNotBlank() }
            ?: gameId?.let { GameCatalog.descriptorFor(this, it).defaultDirName }
            ?: "default"
        val gameTitle = intent.getStringExtra(EXTRA_GAME_TITLE)?.takeIf { it.isNotBlank() }
            ?: gameId?.let { GameCatalog.descriptorFor(this, it).title }
            ?: gameKey
        title = "$gameTitle · ${getString(R.string.action_ai_translate)}"

        accentColor = gameId?.let { GameCatalog.descriptorFor(this, it).accentColor }
            ?: UiKit.resolveGameAccentColor(context = this, gameId = null, dirName = gameKey)

        bindViews()
        populatePresets()
        loadIntoViews()
        applyAccent()
        wireListeners()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putString(STATE_GAME_KEY, gameKey)
    }

    override fun onDestroy() {
        activeTestCancel?.cancel()
        activeTestCancel = null
        scope.cancel()
        super.onDestroy()
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            finish()
            return true
        }
        return super.onOptionsItemSelected(item)
    }

    private fun bindViews() {
        switchEnabled = findViewById(R.id.switch_ai_enabled)
        headerSummary = findViewById(R.id.ai_header_summary)
        btnModeOverlay = findViewById(R.id.btn_ai_mode_overlay)
        btnModeInject = findViewById(R.id.btn_ai_mode_inject)
        modeHintView = findViewById(R.id.ai_mode_hint)
        overlayCard = findViewById(R.id.ai_overlay_card)
        btnTestConnection = findViewById(R.id.btn_ai_test_connection)
        btnClearCache = findViewById(R.id.btn_ai_clear_cache)
        testResultView = findViewById(R.id.ai_test_result)
        inputBaseUrl = findViewById(R.id.input_ai_base_url)
        inputApiKey = findViewById(R.id.input_ai_api_key)
        btnToggleKey = findViewById(R.id.btn_ai_toggle_key)
        inputModel = findViewById(R.id.input_ai_model)
        btnTargetLang = findViewById(R.id.btn_ai_target_lang)
        btnSourceLang = findViewById(R.id.btn_ai_source_lang)
        labelContextTurns = findViewById(R.id.label_ai_context_turns)
        seekContextTurns = findViewById(R.id.seek_ai_context_turns)
        labelPrefetch = findViewById(R.id.label_ai_prefetch)
        seekPrefetch = findViewById(R.id.seek_ai_prefetch)
        labelTimeout = findViewById(R.id.label_ai_timeout)
        seekTimeout = findViewById(R.id.seek_ai_timeout)
        inputGlossary = findViewById(R.id.input_ai_glossary)
        inputCustomPrompt = findViewById(R.id.input_ai_custom_prompt)
        switchShowOriginal = findViewById(R.id.switch_ai_show_original)
        labelFontSize = findViewById(R.id.label_ai_font_size)
        seekFontSize = findViewById(R.id.seek_ai_font_size)
        labelAlpha = findViewById(R.id.label_ai_alpha)
        seekAlpha = findViewById(R.id.seek_ai_alpha)
        btnSave = findViewById(R.id.btn_ai_save)
    }

    private fun populatePresets() {
        val row = findViewById<LinearLayout>(R.id.ai_preset_row)
        row.removeAllViews()
        val accent = accentColor ?: UiKit.primaryColor(this)
        AiTranslateConfig.PROVIDER_PRESETS.forEachIndexed { index, preset ->
            val btn = Button(this, null, 0, R.style.Widget_Launcher_Button).apply {
                text = preset.label
                minHeight = UiKit.dpInt(this@AiTranslateSettingsActivity, 36)
                setPadding(
                    UiKit.dpInt(this@AiTranslateSettingsActivity, 12),
                    UiKit.dpInt(this@AiTranslateSettingsActivity, 6),
                    UiKit.dpInt(this@AiTranslateSettingsActivity, 12),
                    UiKit.dpInt(this@AiTranslateSettingsActivity, 6)
                )
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    if (index > 0) marginStart = UiKit.dpInt(this@AiTranslateSettingsActivity, 6)
                }
                UiKit.styleTonalAccentButton(this, accent)
                setOnClickListener {
                    inputBaseUrl.setText(preset.baseUrl)
                    inputModel.setText(preset.defaultModel)
                    Toast.makeText(
                        this@AiTranslateSettingsActivity,
                        getString(R.string.ai_translate_preset_applied, preset.label),
                        Toast.LENGTH_SHORT
                    ).show()
                }
            }
            row.addView(btn)
        }
    }

    private fun loadIntoViews() {
        globalConfig = AiTranslateConfig.load(this)
        val game = globalConfig.forGame(gameKey)

        switchEnabled.isChecked = game.enabled
        selectedDisplayMode = AiTranslateConfig.normalizeDisplayMode(game.displayMode)
        inputBaseUrl.setText(globalConfig.apiBaseUrl)
        inputApiKey.setText(globalConfig.apiKey)
        inputModel.setText(globalConfig.model)
        selectedTargetLang = game.targetLanguageOverride.ifBlank { globalConfig.targetLanguage }
        selectedSourceLang = game.sourceLanguage.ifBlank { AiTranslateConfig.SOURCE_AUTO }
        btnTargetLang.text = selectedTargetLang
        btnSourceLang.text = sourceLanguageDisplayLabel(selectedSourceLang)

        seekContextTurns.progress = (globalConfig.contextTurns - AiTranslateConfig.MIN_CONTEXT_TURNS)
            .coerceIn(0, seekContextTurns.max)
        seekPrefetch.progress = (globalConfig.prefetchCount - AiTranslateConfig.MIN_PREFETCH_COUNT)
            .coerceIn(0, seekPrefetch.max)
        seekTimeout.progress = (globalConfig.timeoutSeconds - AiTranslateConfig.MIN_TIMEOUT_SECONDS)
            .coerceIn(0, seekTimeout.max)
        inputGlossary.setText(game.glossary)
        inputCustomPrompt.setText(game.customPrompt)

        switchShowOriginal.isChecked = globalConfig.showOriginalText
        seekFontSize.progress = (globalConfig.overlayFontSizeSp - AiTranslateConfig.MIN_FONT_SIZE_SP)
            .coerceIn(0, seekFontSize.max)
        seekAlpha.progress = (globalConfig.overlayAlphaPercent - AiTranslateConfig.MIN_ALPHA_PERCENT)
            .coerceIn(0, seekAlpha.max)

        updateSliderLabels()
        refreshHeaderSummary()
    }

    private fun applyAccent() {
        val accent = accentColor ?: UiKit.primaryColor(this)
        findViewById<View>(R.id.ai_header_card)?.background =
            UiKit.accentCard(this, accent, R.dimen.ui_radius_card, clickable = false)
        UiKit.tintSwitch(switchEnabled, accent)
        UiKit.tintSwitch(switchShowOriginal, accent)
        listOf(seekContextTurns, seekPrefetch, seekTimeout, seekFontSize, seekAlpha).forEach {
            UiKit.tintSeekBar(it, accent)
        }
        listOf(btnTestConnection, btnClearCache, btnTargetLang, btnSourceLang).forEach {
            UiKit.styleTonalAccentButton(it, accent)
        }
        btnToggleKey.setTextColor(UiKit.accentOnSurface(this, accent))
        btnSave.background = UiKit.accentButtonBackground(this, accent, 14f)
        btnSave.setTextColor(UiKit.contrastOn(accent))
        updateModeButtonsUi()
    }

    private fun updateModeButtonsUi() {
        val accent = accentColor ?: UiKit.primaryColor(this)
        val isInject = selectedDisplayMode == AiTranslateConfig.MODE_INJECT
        if (isInject) {
            btnModeInject.background = UiKit.accentButtonBackground(this, accent, 12f)
            btnModeInject.setTextColor(UiKit.contrastOn(accent))
            UiKit.styleTonalAccentButton(btnModeOverlay, accent)
            modeHintView.setText(R.string.ai_translate_mode_inject_hint)
            overlayCard.visibility = View.GONE
        } else {
            btnModeOverlay.background = UiKit.accentButtonBackground(this, accent, 12f)
            btnModeOverlay.setTextColor(UiKit.contrastOn(accent))
            UiKit.styleTonalAccentButton(btnModeInject, accent)
            modeHintView.setText(R.string.ai_translate_mode_overlay_hint)
            overlayCard.visibility = View.VISIBLE
        }
    }

    private fun wireListeners() {
        btnToggleKey.setOnClickListener {
            apiKeyVisible = !apiKeyVisible
            val sel = inputApiKey.selectionEnd.coerceAtLeast(0)
            inputApiKey.transformationMethod = if (apiKeyVisible) {
                HideReturnsTransformationMethod.getInstance()
            } else {
                PasswordTransformationMethod.getInstance()
            }
            inputApiKey.setSelection(sel.coerceAtMost(inputApiKey.text?.length ?: 0))
            btnToggleKey.setText(if (apiKeyVisible) R.string.ai_translate_hide_key else R.string.ai_translate_show_key)
        }

        btnTargetLang.setOnClickListener { showTargetLanguagePicker() }
        btnSourceLang.setOnClickListener { showSourceLanguagePicker() }

        val sliderListener = object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) {
                updateSliderLabels()
            }
            override fun onStartTrackingTouch(seekBar: SeekBar?) {}
            override fun onStopTrackingTouch(seekBar: SeekBar?) {}
        }
        seekContextTurns.setOnSeekBarChangeListener(sliderListener)
        seekPrefetch.setOnSeekBarChangeListener(sliderListener)
        seekTimeout.setOnSeekBarChangeListener(sliderListener)
        seekFontSize.setOnSeekBarChangeListener(sliderListener)
        seekAlpha.setOnSeekBarChangeListener(sliderListener)

        switchEnabled.setOnCheckedChangeListener { _, _ ->
            saveConfig(showToast = false)
            refreshHeaderSummary()
        }

        btnModeOverlay.setOnClickListener {
            if (selectedDisplayMode != AiTranslateConfig.MODE_OVERLAY) {
                selectedDisplayMode = AiTranslateConfig.MODE_OVERLAY
                updateModeButtonsUi()
                saveConfig(showToast = false)
                refreshHeaderSummary()
            }
        }
        btnModeInject.setOnClickListener {
            if (selectedDisplayMode != AiTranslateConfig.MODE_INJECT) {
                selectedDisplayMode = AiTranslateConfig.MODE_INJECT
                updateModeButtonsUi()
                saveConfig(showToast = false)
                refreshHeaderSummary()
            }
        }

        btnTestConnection.setOnClickListener { runConnectionTest() }
        btnClearCache.setOnClickListener { confirmClearCache() }
        btnSave.setOnClickListener {
            saveConfig(showToast = true)
            refreshHeaderSummary()
        }
    }

    private fun updateSliderLabels() {
        val turns = AiTranslateConfig.MIN_CONTEXT_TURNS + seekContextTurns.progress
        val prefetch = AiTranslateConfig.MIN_PREFETCH_COUNT + seekPrefetch.progress
        val timeout = AiTranslateConfig.MIN_TIMEOUT_SECONDS + seekTimeout.progress
        val fontSp = AiTranslateConfig.MIN_FONT_SIZE_SP + seekFontSize.progress
        val alphaPct = AiTranslateConfig.MIN_ALPHA_PERCENT + seekAlpha.progress

        labelContextTurns.text = getString(R.string.ai_translate_context_turns_fmt, turns)
        labelPrefetch.text = if (prefetch <= 0) {
            getString(R.string.ai_translate_prefetch_off)
        } else {
            getString(R.string.ai_translate_prefetch_fmt, prefetch)
        }
        labelTimeout.text = getString(R.string.ai_translate_timeout_fmt, timeout)
        labelFontSize.text = getString(R.string.ai_translate_font_size_fmt, fontSp)
        labelAlpha.text = getString(R.string.ai_translate_alpha_fmt, alphaPct)
    }

    private fun refreshHeaderSummary() {
        val model = inputModel.text?.toString()?.trim().orEmpty().ifEmpty { AiTranslateConfig.DEFAULT_MODEL }
        val appCtx = applicationContext
        val key = gameKey
        scope.launch {
            val cached = withContext(Dispatchers.IO) { AiTranslateCache.count(appCtx, key) }
            if (isFinishing || isDestroyed) return@launch
            headerSummary.text = getString(
                R.string.ai_translate_header_summary,
                model,
                selectedTargetLang,
                cached
            )
        }
    }

    private fun buildConfigFromInputs(): AiTranslateConfig.GlobalConfig {
        val latest = AiTranslateConfig.load(this)
        val updatedGames = LinkedHashMap(latest.games)
        updatedGames[gameKey] = AiTranslateConfig.GameSettings(
            enabled = switchEnabled.isChecked,
            displayMode = selectedDisplayMode,
            sourceLanguage = selectedSourceLang,
            targetLanguageOverride = "",
            glossary = inputGlossary.text?.toString()?.trim().orEmpty(),
            customPrompt = inputCustomPrompt.text?.toString()?.trim().orEmpty()
        )
        return latest.copy(
            apiBaseUrl = inputBaseUrl.text?.toString()?.trim().orEmpty(),
            apiKey = inputApiKey.text?.toString()?.trim().orEmpty(),
            model = inputModel.text?.toString()?.trim().orEmpty(),
            targetLanguage = selectedTargetLang,
            contextTurns = AiTranslateConfig.MIN_CONTEXT_TURNS + seekContextTurns.progress,
            prefetchCount = AiTranslateConfig.MIN_PREFETCH_COUNT + seekPrefetch.progress,
            timeoutSeconds = AiTranslateConfig.MIN_TIMEOUT_SECONDS + seekTimeout.progress,
            showOriginalText = switchShowOriginal.isChecked,
            overlayFontSizeSp = AiTranslateConfig.MIN_FONT_SIZE_SP + seekFontSize.progress,
            overlayAlphaPercent = AiTranslateConfig.MIN_ALPHA_PERCENT + seekAlpha.progress,
            games = updatedGames
        )
    }

    private fun saveConfig(showToast: Boolean): AiTranslateConfig.GlobalConfig {
        val saved = AiTranslateConfig.save(this, buildConfigFromInputs())
        globalConfig = saved
        if (showToast) {
            Toast.makeText(this, R.string.ai_translate_saved, Toast.LENGTH_SHORT).show()
        }
        return saved
    }

    private fun runConnectionTest() {
        if (testInFlight) return
        val draft = buildConfigFromInputs().effectiveForGame(gameKey)
        if (!draft.isEndpointConfigured()) {
            showTestMessage(getString(R.string.ai_translate_err_missing_endpoint), isError = true)
            return
        }
        if (!draft.isReadyToTranslate()) {
            showTestMessage(getString(R.string.ai_translate_err_missing_key), isError = true)
            return
        }
        saveConfig(showToast = false)
        testInFlight = true
        btnTestConnection.isEnabled = false
        showTestMessage(getString(R.string.ai_translate_testing), isError = false)
        val cancelHandle = OpenAiTranslateClient.CancelHandle()
        activeTestCancel = cancelHandle

        scope.launch {
            val outcome = withContext(Dispatchers.IO) {
                try {
                    Result.success(OpenAiTranslateClient.testConnection(draft, cancelHandle))
                } catch (e: Throwable) {
                    Result.failure(e)
                }
            }
            testInFlight = false
            activeTestCancel = null
            if (isFinishing || isDestroyed) return@launch
            btnTestConnection.isEnabled = true
            outcome.onSuccess { res ->
                showTestMessage(
                    getString(R.string.ai_translate_test_ok, res.latencyMs, res.translatedText),
                    isError = false
                )
            }.onFailure { err ->
                showTestMessage(
                    getString(R.string.ai_translate_test_fail, err.message ?: err.javaClass.simpleName),
                    isError = true
                )
            }
        }
    }

    private fun showTestMessage(msg: String, isError: Boolean) {
        testResultView.text = msg
        testResultView.setTextColor(
            if (isError) getColor(R.color.tone_danger_fg) else getColor(R.color.ui_text_secondary)
        )
        testResultView.visibility = View.VISIBLE
    }

    private fun confirmClearCache() {
        val dlg = AlertDialog.Builder(this)
            .setTitle(R.string.ai_translate_clear_cache_title)
            .setMessage(R.string.ai_translate_clear_cache_msg)
            .setPositiveButton(R.string.ok) { _, _ ->
                val appCtx = applicationContext
                val key = gameKey
                scope.launch {
                    withContext(Dispatchers.IO) { AiTranslateCache.clear(appCtx, key) }
                    if (isFinishing || isDestroyed) return@launch
                    Toast.makeText(
                        this@AiTranslateSettingsActivity,
                        R.string.ai_translate_cache_cleared,
                        Toast.LENGTH_SHORT
                    ).show()
                    refreshHeaderSummary()
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
        accentColor?.let { UiKit.tintAlertDialog(dlg, it) }
    }

    private fun showTargetLanguagePicker() {
        val options = AiTranslateConfig.TARGET_LANGUAGE_OPTIONS.toTypedArray()
        val checked = options.indexOf(selectedTargetLang).coerceAtLeast(0)
        val dlg = AlertDialog.Builder(this)
            .setTitle(R.string.ai_translate_target_lang)
            .setSingleChoiceItems(options, checked) { dialog, which ->
                selectedTargetLang = options[which]
                btnTargetLang.text = selectedTargetLang
                dialog.dismiss()
                refreshHeaderSummary()
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
        accentColor?.let { UiKit.tintAlertDialog(dlg, it) }
    }

    private fun showSourceLanguagePicker() {
        val rawOptions = AiTranslateConfig.SOURCE_LANGUAGE_OPTIONS
        val labels = rawOptions.map { sourceLanguageDisplayLabel(it) }.toTypedArray()
        val checked = rawOptions.indexOf(selectedSourceLang).coerceAtLeast(0)
        val dlg = AlertDialog.Builder(this)
            .setTitle(R.string.ai_translate_source_lang)
            .setSingleChoiceItems(labels, checked) { dialog, which ->
                selectedSourceLang = rawOptions[which]
                btnSourceLang.text = labels[which]
                dialog.dismiss()
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
        accentColor?.let { UiKit.tintAlertDialog(dlg, it) }
    }

    private fun sourceLanguageDisplayLabel(code: String): String =
        if (code == AiTranslateConfig.SOURCE_AUTO) getString(R.string.ai_translate_source_auto) else code
}
