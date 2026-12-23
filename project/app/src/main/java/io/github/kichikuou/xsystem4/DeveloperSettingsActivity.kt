package io.github.kichikuou.xsystem4

import android.app.ActivityManager
import android.app.AlertDialog
import android.app.Dialog
import android.content.Context
import android.content.Intent
import android.graphics.Typeface
import android.os.Build
import android.os.Bundle
import android.os.Process
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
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
 * Developer & Debugging Settings screen opened from [SettingsActivity].
 *
 * Provides persistent full logging across UI and `:game` processes, live logcat capture,
 * diagnostic bundle export, in-game performance/touch HUD toggles, low-level engine runtime
 * overrides (RGBA FBO, VSync, SDL audio driver, System 3.x renderer, JSON saves, extra CLI
 * args), and runtime process tools.
 */
class DeveloperSettingsActivity : ThemedActivity() {

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val trackedDialogs = mutableListOf<Dialog>()

    private var config: DeveloperConfig.Config = DeveloperConfig.Config()
    private var busyExportOrLogcat = false

    private lateinit var logStatusView: TextView
    private lateinit var switchFullLog: Switch
    private lateinit var switchSdlVerbose: Switch
    private lateinit var switchGlesDebug: Switch
    private lateinit var switchResumeTrace: Switch
    private lateinit var switchSys4Echo: Switch
    private lateinit var valueSys35DebugLevel: TextView
    private lateinit var btnViewFullLog: Button
    private lateinit var btnCaptureLogcat: Button
    private lateinit var btnExportBundle: Button
    private lateinit var btnClearLogs: Button

    private lateinit var switchPerfHud: Switch
    private lateinit var switchTouchDebug: Switch

    private lateinit var switchShaderCache: Switch
    private lateinit var valueShaderCacheStats: TextView
    private lateinit var switchForceRgba: Switch
    private lateinit var valueVsync: TextView
    private lateinit var valueAudioDriver: TextView
    private lateinit var valueSys35Renderer: TextView
    private lateinit var valueSys4SaveFormat: TextView
    private lateinit var valueExtraArgs: TextView

    private lateinit var envSnapshotContainer: LinearLayout
    private lateinit var btnKillGame: Button
    private lateinit var btnTestError: Button
    private lateinit var btnResetAll: Button

    private fun <T : Dialog> trackDialog(dlg: T): T {
        trackedDialogs.removeAll { !it.isShowing }
        trackedDialogs.add(dlg)
        CustomPalette.applyToDialog(dlg)
        return dlg
    }

    private fun showTrackedDialog(builder: AlertDialog.Builder): AlertDialog? {
        if (isFinishing || isDestroyed) return null
        val dlg = builder.create()
        dlg.show()
        return trackDialog(dlg)
    }

    private fun dismissTrackedDialogs() {
        for (dlg in trackedDialogs.toList()) {
            if (dlg.isShowing) {
                try {
                    dlg.dismiss()
                } catch (_: Throwable) {
                }
            }
        }
        trackedDialogs.clear()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_developer_settings)
        HighRefreshRate.preferSmoothScrolling(findViewById(R.id.dev_scroll_view))
        actionBar?.setDisplayHomeAsUpEnabled(true)

        findViewById<View>(R.id.dev_card_logging).clipToOutline = true
        findViewById<View>(R.id.dev_card_overlay).clipToOutline = true
        findViewById<View>(R.id.dev_card_engine).clipToOutline = true
        findViewById<View>(R.id.dev_card_tools).clipToOutline = true

        bindViews()
        applyThemeStyling()
        wireListeners()
    }

    override fun onResume() {
        super.onResume()
        reloadState()
    }

    override fun onDestroy() {
        dismissTrackedDialogs()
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
        logStatusView = findViewById(R.id.dev_log_status)
        switchFullLog = findViewById(R.id.switch_dev_full_log)
        switchSdlVerbose = findViewById(R.id.switch_dev_sdl_verbose)
        switchGlesDebug = findViewById(R.id.switch_dev_gles_debug)
        switchResumeTrace = findViewById(R.id.switch_dev_resume_trace)
        switchSys4Echo = findViewById(R.id.switch_dev_sys4_echo)
        valueSys35DebugLevel = findViewById(R.id.value_dev_sys35_debug_level)
        btnViewFullLog = findViewById(R.id.btn_dev_view_full_log)
        btnCaptureLogcat = findViewById(R.id.btn_dev_capture_logcat)
        btnExportBundle = findViewById(R.id.btn_dev_export_bundle)
        btnClearLogs = findViewById(R.id.btn_dev_clear_logs)

        switchPerfHud = findViewById(R.id.switch_dev_perf_hud)
        switchTouchDebug = findViewById(R.id.switch_dev_touch_debug)

        switchShaderCache = findViewById(R.id.switch_dev_shader_cache)
        valueShaderCacheStats = findViewById(R.id.value_dev_shader_cache_stats)
        switchForceRgba = findViewById(R.id.switch_dev_force_rgba)
        valueVsync = findViewById(R.id.value_dev_vsync)
        valueAudioDriver = findViewById(R.id.value_dev_audio_driver)
        valueSys35Renderer = findViewById(R.id.value_dev_sys35_renderer)
        valueSys4SaveFormat = findViewById(R.id.value_dev_sys4_save_format)
        valueExtraArgs = findViewById(R.id.value_dev_extra_args)

        envSnapshotContainer = findViewById(R.id.dev_env_snapshot)
        btnKillGame = findViewById(R.id.btn_dev_kill_game)
        btnTestError = findViewById(R.id.btn_dev_test_error)
        btnResetAll = findViewById(R.id.btn_dev_reset_all)
    }

    private fun applyThemeStyling() {
        val accent = UiKit.primaryColor(this)
        listOf(
            switchFullLog,
            switchSdlVerbose,
            switchGlesDebug,
            switchResumeTrace,
            switchSys4Echo,
            switchPerfHud,
            switchTouchDebug,
            switchShaderCache,
            switchForceRgba
        ).forEach { UiKit.tintSwitch(it, accent) }

        UiKit.styleChip(logStatusView, UiKit.Tone.NEUTRAL)

        listOf(
            btnViewFullLog,
            btnCaptureLogcat,
            btnExportBundle,
            btnClearLogs,
            btnKillGame,
            btnTestError
        ).forEach { UiKit.styleTonalAccentButton(it, accent) }

        UiKit.styleWhiteDangerButton(btnResetAll)
    }

    private fun wireListeners() {
        findViewById<View>(R.id.row_dev_full_log).setOnClickListener {
            updateConfig { it.copy(fullLogEnabled = !it.fullLogEnabled) }
            if (config.fullLogEnabled) {
                DeveloperLogger.appendLine(this, "DeveloperSettings", "INFO", "Full logging enabled by user")
            }
            refreshLogStatusAsync()
        }
        findViewById<View>(R.id.row_dev_sdl_verbose).setOnClickListener {
            updateConfig { it.copy(sdlVerboseLog = !it.sdlVerboseLog) }
        }
        findViewById<View>(R.id.row_dev_gles_debug).setOnClickListener {
            updateConfig { it.copy(glesDebugEnabled = !it.glesDebugEnabled) }
        }
        findViewById<View>(R.id.row_dev_resume_trace).setOnClickListener {
            updateConfig { it.copy(resumeTraceEnabled = !it.resumeTraceEnabled) }
        }
        findViewById<View>(R.id.row_dev_sys4_echo).setOnClickListener {
            updateConfig { it.copy(xsystem4EchoMessages = !it.xsystem4EchoMessages) }
        }
        findViewById<View>(R.id.row_dev_sys35_debug_level).setOnClickListener {
            showSys35DebugLevelDialog()
        }

        btnViewFullLog.setOnClickListener { openFullLogViewer() }
        btnCaptureLogcat.setOnClickListener { captureAndShowLogcat() }
        btnExportBundle.setOnClickListener { exportDiagnosticBundle() }
        btnClearLogs.setOnClickListener { confirmClearDebugLogs() }

        findViewById<View>(R.id.row_dev_perf_hud).setOnClickListener {
            updateConfig { it.copy(showPerfHud = !it.showPerfHud) }
        }
        findViewById<View>(R.id.row_dev_touch_debug).setOnClickListener {
            updateConfig { it.copy(showTouchDebug = !it.showTouchDebug) }
        }

        findViewById<View>(R.id.row_dev_shader_cache).setOnClickListener {
            updateConfig { it.copy(glesShaderCacheEnabled = !it.glesShaderCacheEnabled) }
        }
        findViewById<View>(R.id.row_dev_clear_shader_cache).setOnClickListener {
            confirmClearShaderCache()
        }
        findViewById<View>(R.id.row_dev_force_rgba).setOnClickListener {
            updateConfig { it.copy(forceRgbaFbo = !it.forceRgbaFbo) }
        }
        findViewById<View>(R.id.row_dev_vsync).setOnClickListener { showVsyncPicker() }
        findViewById<View>(R.id.row_dev_audio_driver).setOnClickListener { showAudioDriverPicker() }
        findViewById<View>(R.id.row_dev_sys35_renderer).setOnClickListener { showSys35RendererPicker() }
        findViewById<View>(R.id.row_dev_sys4_save_format).setOnClickListener { showSys4SaveFormatPicker() }
        findViewById<View>(R.id.row_dev_extra_args).setOnClickListener { showExtraArgsEditor() }

        findViewById<View>(R.id.row_dev_render_test).setOnClickListener {
            startActivity(Intent(this, RenderTestActivity::class.java))
        }
        btnKillGame.setOnClickListener { killGameProcessAction() }
        btnTestError.setOnClickListener { generateTestErrorAction() }
        btnResetAll.setOnClickListener { confirmResetAll() }
    }

    private fun updateConfig(transform: (DeveloperConfig.Config) -> DeveloperConfig.Config) {
        var changed = false
        config = DeveloperConfig.update(this) { current ->
            val next = transform(current)
            changed = next.copy(keepScreenOn = current.keepScreenOn) != current
            next
        }
        bindConfigToUi()
        if (changed) GameRestartHint.showIfGameRunning(this)
    }

    private fun reloadState() {
        config = DeveloperConfig.load(this)
        bindConfigToUi()
        refreshLogStatusAsync()
        refreshShaderCacheStatsAsync()
        refreshEnvSnapshot()
    }

    private fun bindConfigToUi() {
        switchFullLog.isChecked = config.fullLogEnabled
        switchSdlVerbose.isChecked = config.sdlVerboseLog
        switchGlesDebug.isChecked = config.glesDebugEnabled
        switchResumeTrace.isChecked = config.resumeTraceEnabled
        switchSys4Echo.isChecked = config.xsystem4EchoMessages
        valueSys35DebugLevel.text = sys35DebugLevelLabel(config.xsystem35DebugLevel)

        switchPerfHud.isChecked = config.showPerfHud
        switchTouchDebug.isChecked = config.showTouchDebug

        switchShaderCache.isChecked = config.glesShaderCacheEnabled
        switchForceRgba.isChecked = config.forceRgbaFbo
        valueVsync.text = vsyncLabel(config.vsyncOverride)
        valueAudioDriver.text = audioDriverLabel(config.audioDriverOverride)
        valueSys35Renderer.text = sys35RendererLabel(config.sys35RendererOverride)
        valueSys4SaveFormat.text = sys4SaveFormatLabel(config.sys4SaveFormatOverride)
        valueExtraArgs.text = config.extraEngineArgs.ifBlank { getString(R.string.dev_extra_args_empty) }
    }

    private fun refreshLogStatusAsync() {
        val appCtx = applicationContext
        val accent = UiKit.primaryColor(this)
        scope.launch {
            val stats = withContext(Dispatchers.IO) { DeveloperLogger.stats(appCtx) }
            if (isFinishing || isDestroyed) return@launch
            if (stats.exists) {
                logStatusView.text = getString(
                    R.string.dev_log_status_fmt,
                    DeveloperLogger.formatBytes(stats.totalBytes),
                    stats.activeLines
                )
                UiKit.styleAccentChip(logStatusView, accent, dot = true)
            } else {
                logStatusView.text = getString(R.string.dev_log_status_empty)
                UiKit.styleChip(logStatusView, UiKit.Tone.NEUTRAL)
            }
        }
    }

    private fun refreshShaderCacheStatsAsync() {
        val appCtx = applicationContext
        scope.launch {
            val stats = withContext(Dispatchers.IO) { DeveloperConfig.shaderCacheStats(appCtx) }
            if (isFinishing || isDestroyed) return@launch
            valueShaderCacheStats.text = if (stats.fileCount > 0) {
                getString(
                    R.string.dev_shader_cache_stats_fmt,
                    stats.fileCount,
                    DeveloperLogger.formatBytes(stats.totalBytes)
                )
            } else {
                getString(R.string.dev_shader_cache_empty)
            }
        }
    }

    private fun confirmClearShaderCache() {
        val appCtx = applicationContext
        scope.launch {
            val stats = withContext(Dispatchers.IO) { DeveloperConfig.shaderCacheStats(appCtx) }
            if (isFinishing || isDestroyed) return@launch
            if (stats.fileCount == 0 && stats.totalBytes == 0L) {
                Toast.makeText(
                    this@DeveloperSettingsActivity,
                    R.string.dev_clear_shader_cache_empty_toast,
                    Toast.LENGTH_SHORT
                ).show()
                return@launch
            }
            showTrackedDialog(
                AlertDialog.Builder(this@DeveloperSettingsActivity)
                    .setTitle(R.string.dev_clear_shader_cache_title)
                    .setMessage(
                        getString(
                            R.string.dev_clear_shader_cache_msg,
                            stats.fileCount,
                            DeveloperLogger.formatBytes(stats.totalBytes)
                        )
                    )
                    .setPositiveButton(R.string.ok) { _, _ ->
                        scope.launch {
                            val removed = withContext(Dispatchers.IO) {
                                DeveloperConfig.clearShaderCache(appCtx)
                            }
                            if (isFinishing || isDestroyed) return@launch
                            Toast.makeText(
                                this@DeveloperSettingsActivity,
                                getString(R.string.dev_clear_shader_cache_done, removed),
                                Toast.LENGTH_SHORT
                            ).show()
                            refreshShaderCacheStatsAsync()
                        }
                    }
                    .setNegativeButton(R.string.cancel, null)
            )
        }
    }

    private fun refreshEnvSnapshot() {
        val am = getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        val memInfo = ActivityManager.MemoryInfo()
        val hasMem = am != null && run {
            am.getMemoryInfo(memInfo)
            memInfo.totalMem > 0L
        }
        val pids = DeveloperLogger.findGameProcessPids(this)
        val pidText = if (pids.isEmpty()) {
            getString(R.string.dev_game_proc_stopped)
        } else {
            getString(R.string.dev_game_proc_running, pids.joinToString(", "))
        }
        val ramText = if (hasMem) {
            "${DeveloperLogger.formatBytes(memInfo.availMem)} / ${DeveloperLogger.formatBytes(memInfo.totalMem)}"
        } else {
            "N/A"
        }
        val primaryAbi = Build.SUPPORTED_ABIS.firstOrNull().orEmpty().ifEmpty { "unknown" }
        val bits = if (Process.is64Bit()) "64-bit" else "32-bit"

        val rows = listOf(
            Triple(
                getString(R.string.dev_env_label_app),
                "${BuildConfig.VERSION_NAME} (${BuildConfig.VERSION_CODE})",
                TextUtils.TruncateAt.END
            ),
            Triple(
                getString(R.string.dev_env_label_device),
                "${Build.MODEL} · API ${Build.VERSION.SDK_INT} · $primaryAbi ($bits)",
                TextUtils.TruncateAt.END
            ),
            Triple(
                getString(R.string.dev_env_label_ram),
                ramText,
                TextUtils.TruncateAt.END
            ),
            Triple(
                getString(R.string.dev_env_label_storage),
                AppStorage.activeDisplayPath(this),
                TextUtils.TruncateAt.MIDDLE
            ),
            Triple(
                getString(R.string.dev_env_label_game_proc),
                pidText,
                TextUtils.TruncateAt.END
            )
        )

        envSnapshotContainer.removeAllViews()
        val rowPadV = UiKit.dpInt(this, 4)
        val gap = UiKit.dpInt(this, 12)
        for ((label, value, truncate) in rows) {
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(0, rowPadV, 0, rowPadV)
            }
            val labelTv = TextView(this).apply {
                text = label
                setTextColor(getColor(R.color.ui_text_secondary))
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                maxLines = 1
            }
            val valueTv = TextView(this).apply {
                text = value
                setTextColor(getColor(R.color.ui_text_primary))
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                gravity = Gravity.END
                maxLines = 1
                ellipsize = truncate
            }
            row.addView(
                labelTv,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply { marginEnd = gap }
            )
            row.addView(
                valueTv,
                LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
            )
            envSnapshotContainer.addView(row)
        }
    }

    private fun openFullLogViewer() {
        val appCtx = applicationContext
        scope.launch {
            val text = withContext(Dispatchers.IO) { DeveloperLogger.readFullLogText(appCtx) }
            if (isFinishing || isDestroyed) return@launch
            if (text.isBlank()) {
                Toast.makeText(this@DeveloperSettingsActivity, R.string.dev_full_log_empty_toast, Toast.LENGTH_SHORT).show()
                return@launch
            }
            val report = DeveloperLogger.buildReportData(
                kind = ErrorReportKit.ErrorKind.RUNTIME,
                subtitle = getString(R.string.dev_full_log_title),
                summary = DeveloperLogger.fullLogFile(appCtx).name,
                fullText = text,
                filePrefix = "AliceHub_FullLog"
            )
            ErrorReportKit.showReportDialog(this@DeveloperSettingsActivity, report)?.let { trackDialog(it) }
        }
    }

    private fun captureAndShowLogcat() {
        if (busyExportOrLogcat) return
        busyExportOrLogcat = true
        Toast.makeText(this, R.string.dev_capturing_logcat, Toast.LENGTH_SHORT).show()
        scope.launch {
            val text = withContext(Dispatchers.IO) { DeveloperLogger.captureLogcat(2500) }
            busyExportOrLogcat = false
            if (isFinishing || isDestroyed) return@launch
            val report = DeveloperLogger.buildReportData(
                kind = ErrorReportKit.ErrorKind.RUNTIME,
                subtitle = getString(R.string.dev_btn_capture_logcat),
                summary = "logcat -d -v threadtime -t 2500",
                fullText = text,
                filePrefix = "AliceHub_Logcat"
            )
            ErrorReportKit.showReportDialog(this@DeveloperSettingsActivity, report)?.let { trackDialog(it) }
        }
    }

    private fun exportDiagnosticBundle() {
        if (busyExportOrLogcat) return
        busyExportOrLogcat = true
        Toast.makeText(this, R.string.dev_building_bundle, Toast.LENGTH_SHORT).show()
        val appCtx = applicationContext
        scope.launch {
            val bundleText = withContext(Dispatchers.IO) {
                DeveloperLogger.buildDiagnosticBundleText(appCtx, includeLogcat = true)
            }
            busyExportOrLogcat = false
            if (isFinishing || isDestroyed) return@launch
            val report = DeveloperLogger.buildReportData(
                kind = ErrorReportKit.ErrorKind.RUNTIME,
                subtitle = getString(R.string.dev_btn_export_bundle),
                summary = "AliceHub v${BuildConfig.VERSION_NAME}",
                fullText = bundleText,
                filePrefix = "AliceHub_Diagnostics"
            )
            ErrorReportKit.showReportDialog(this@DeveloperSettingsActivity, report)?.let { trackDialog(it) }
        }
    }

    private fun confirmClearDebugLogs() {
        showTrackedDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.dev_clear_logs_title)
                .setMessage(R.string.dev_clear_logs_msg)
                .setPositiveButton(R.string.ok) { _, _ ->
                    val appCtx = applicationContext
                    scope.launch {
                        val count = withContext(Dispatchers.IO) { DeveloperLogger.clearDebugLogs(appCtx) }
                        if (isFinishing || isDestroyed) return@launch
                        Toast.makeText(
                            this@DeveloperSettingsActivity,
                            getString(R.string.dev_clear_logs_done, count),
                            Toast.LENGTH_SHORT
                        ).show()
                        refreshLogStatusAsync()
                    }
                }
                .setNegativeButton(R.string.cancel, null)
        )
    }

    private fun showSys35DebugLevelDialog() {
        val levels = (0..5).map { sys35DebugLevelLabel(it) }.toTypedArray()
        showTrackedDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.dev_sys35_debug_level_title)
                .setSingleChoiceItems(levels, config.xsystem35DebugLevel.coerceIn(0, 5)) { dialog, which ->
                    updateConfig { it.copy(xsystem35DebugLevel = which) }
                    dialog.dismiss()
                }
                .setNegativeButton(R.string.cancel, null)
        )
    }

    private fun showVsyncPicker() {
        val opts = DeveloperConfig.VSYNC_OPTIONS
        val labels = opts.map { vsyncLabel(it) }.toTypedArray()
        val checked = opts.indexOf(config.vsyncOverride).coerceAtLeast(0)
        showTrackedDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.dev_vsync_title)
                .setSingleChoiceItems(labels, checked) { dialog, which ->
                    updateConfig { it.copy(vsyncOverride = opts[which]) }
                    dialog.dismiss()
                }
                .setNegativeButton(R.string.cancel, null)
        )
    }

    private fun showAudioDriverPicker() {
        val opts = DeveloperConfig.AUDIO_DRIVER_OPTIONS
        val labels = opts.map { audioDriverLabel(it) }.toTypedArray()
        val checked = opts.indexOf(config.audioDriverOverride).coerceAtLeast(0)
        showTrackedDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.dev_audio_driver_title)
                .setSingleChoiceItems(labels, checked) { dialog, which ->
                    updateConfig { it.copy(audioDriverOverride = opts[which]) }
                    dialog.dismiss()
                }
                .setNegativeButton(R.string.cancel, null)
        )
    }

    private fun showSys35RendererPicker() {
        val opts = DeveloperConfig.SYS35_RENDERER_OPTIONS
        val labels = opts.map { sys35RendererLabel(it) }.toTypedArray()
        val checked = opts.indexOf(config.sys35RendererOverride).coerceAtLeast(0)
        showTrackedDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.dev_sys35_renderer_title)
                .setSingleChoiceItems(labels, checked) { dialog, which ->
                    updateConfig { it.copy(sys35RendererOverride = opts[which]) }
                    dialog.dismiss()
                }
                .setNegativeButton(R.string.cancel, null)
        )
    }

    private fun showSys4SaveFormatPicker() {
        val opts = DeveloperConfig.SYS4_SAVE_FORMAT_OPTIONS
        val labels = opts.map { sys4SaveFormatLabel(it) }.toTypedArray()
        val checked = opts.indexOf(config.sys4SaveFormatOverride).coerceAtLeast(0)
        showTrackedDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.dev_sys4_save_format_title)
                .setSingleChoiceItems(labels, checked) { dialog, which ->
                    updateConfig { it.copy(sys4SaveFormatOverride = opts[which]) }
                    dialog.dismiss()
                }
                .setNegativeButton(R.string.cancel, null)
        )
    }

    private fun showExtraArgsEditor() {
        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            val pad = UiKit.dpInt(this@DeveloperSettingsActivity, 18)
            setPadding(pad, UiKit.dpInt(this@DeveloperSettingsActivity, 10), pad, 0)
        }
        val hintTv = TextView(this).apply {
            text = getString(R.string.dev_extra_args_dialog_hint)
            setTextColor(getColor(R.color.ui_text_secondary))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
        }
        val edit = EditText(this).apply {
            setText(config.extraEngineArgs)
            hint = "--msgskip-delay 50"
            typeface = Typeface.MONOSPACE
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
            setSelection(text.length)
        }
        container.addView(hintTv)
        container.addView(edit)
        showTrackedDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.dev_extra_args_title)
                .setView(container)
                .setPositiveButton(R.string.ok) { _, _ ->
                    updateConfig { it.copy(extraEngineArgs = edit.text?.toString()?.trim().orEmpty()) }
                }
                .setNeutralButton(R.string.dev_btn_clear_args) { _, _ ->
                    updateConfig { it.copy(extraEngineArgs = "") }
                }
                .setNegativeButton(R.string.cancel, null)
        )
    }

    private fun killGameProcessAction() {
        val killed = DeveloperLogger.killGameProcesses(this)
        val msg = if (killed > 0) {
            getString(R.string.dev_kill_game_done, killed)
        } else {
            getString(R.string.dev_kill_game_none)
        }
        Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()
        refreshEnvSnapshot()
    }

    private fun generateTestErrorAction() {
        val report = ErrorReportKit.buildDeveloperTestReport(this)
        ErrorReportKit.showReportDialog(this, report)?.let { trackDialog(it) }
    }

    private fun confirmResetAll() {
        showTrackedDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.dev_reset_all_title)
                .setMessage(R.string.dev_reset_all_msg)
                .setPositiveButton(R.string.ok) { _, _ ->
                    val previous = DeveloperConfig.load(this)
                    config = DeveloperConfig.reset(this)
                    bindConfigToUi()
                    Toast.makeText(this, R.string.dev_reset_all_done, Toast.LENGTH_SHORT).show()
                    if (config.copy(keepScreenOn = previous.keepScreenOn) != previous) {
                        GameRestartHint.showIfGameRunning(this)
                    }
                }
                .setNegativeButton(R.string.cancel, null)
        )
    }

    private fun sys35DebugLevelLabel(level: Int): String = when (level) {
        0 -> getString(R.string.dev_sys35_lv_0)
        1 -> getString(R.string.dev_sys35_lv_1)
        2 -> getString(R.string.dev_sys35_lv_2)
        3 -> getString(R.string.dev_sys35_lv_3)
        4 -> getString(R.string.dev_sys35_lv_4)
        else -> getString(R.string.dev_sys35_lv_5)
    }

    private fun vsyncLabel(value: String): String = when (value) {
        DeveloperConfig.VSYNC_ON -> getString(R.string.dev_vsync_on)
        DeveloperConfig.VSYNC_OFF -> getString(R.string.dev_vsync_off)
        else -> getString(R.string.dev_option_auto)
    }

    private fun audioDriverLabel(value: String): String = when (value) {
        DeveloperConfig.AUDIO_AAUDIO -> "AAudio"
        DeveloperConfig.AUDIO_OPENSLES -> "OpenSL ES"
        DeveloperConfig.AUDIO_ANDROID -> "AudioTrack"
        DeveloperConfig.AUDIO_DUMMY -> getString(R.string.dev_audio_dummy)
        else -> getString(R.string.dev_option_auto)
    }

    private fun sys35RendererLabel(value: String): String = when (value) {
        DeveloperConfig.RENDERER_OPENGLES2 -> "OpenGL ES 2"
        DeveloperConfig.RENDERER_SOFTWARE -> getString(R.string.dev_renderer_software)
        else -> getString(R.string.dev_option_auto)
    }

    private fun sys4SaveFormatLabel(value: String): String = when (value) {
        DeveloperConfig.SAVE_FORMAT_JSON -> getString(R.string.dev_save_fmt_json)
        else -> getString(R.string.dev_save_fmt_rsm)
    }
}
