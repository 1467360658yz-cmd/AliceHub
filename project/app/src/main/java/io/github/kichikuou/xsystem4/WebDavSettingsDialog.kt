package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.app.Dialog
import android.graphics.Typeface
import android.text.InputType
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Switch
import android.widget.TextView
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

internal object WebDavSettingsDialog {

    fun show(
        activity: Activity,
        scope: CoroutineScope,
        onConfigChanged: () -> Unit,
        onTrackDialog: (Dialog) -> Unit
    ) {
        if (activity.isFinishing || activity.isDestroyed) return

        val initial = WebDavSaveSync.loadConfig(activity)
        val accent = UiKit.primaryColor(activity)
        val padH = UiKit.dpInt(activity, 20)
        val padV = UiKit.dpInt(activity, 12)
        val gap = UiKit.dpInt(activity, 10)

        val root = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(padH, padV, padH, UiKit.dpInt(activity, 4))
        }

        fun makeFieldLabel(textRes: Int): TextView = TextView(activity).apply {
            setText(textRes)
            textSize = 12f
            setTextColor(activity.getColor(R.color.ui_text_secondary))
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = gap }
        }

        fun makeInput(hintRes: Int, initialText: String, inputTypeFlags: Int): EditText = EditText(activity).apply {
            setHint(hintRes)
            setText(initialText)
            inputType = inputTypeFlags
            isSingleLine = true
            textSize = 14.5f
            setTextColor(activity.getColor(R.color.ui_text_primary))
            setHintTextColor(activity.getColor(R.color.ui_text_tertiary))
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        }

        // Toggle row helper
        fun makeSwitchRow(titleRes: Int, subtitleRes: Int?, checked: Boolean): Pair<LinearLayout, Switch> {
            val row = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(0, UiKit.dpInt(activity, 4), 0, UiKit.dpInt(activity, 4))
            }
            val textCol = LinearLayout(activity).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                    marginEnd = UiKit.dpInt(activity, 12)
                }
            }
            textCol.addView(TextView(activity).apply {
                setText(titleRes)
                textSize = 14.5f
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                setTextColor(activity.getColor(R.color.ui_text_primary))
            })
            if (subtitleRes != null) {
                textCol.addView(TextView(activity).apply {
                    setText(subtitleRes)
                    textSize = 12f
                    setTextColor(activity.getColor(R.color.ui_text_secondary))
                })
            }
            val sw = Switch(activity).apply {
                isChecked = checked
                UiKit.tintSwitch(this, accent)
            }
            row.addView(textCol)
            row.addView(sw)
            row.setOnClickListener { sw.toggle() }
            return Pair(row, sw)
        }

        val (enableRow, switchEnable) = makeSwitchRow(
            R.string.webdav_enable,
            null,
            initial.enabled || !initial.isConfigured
        )
        val (autoRow, switchAuto) = makeSwitchRow(
            R.string.webdav_auto_sync,
            R.string.webdav_auto_sync_desc,
            initial.autoSync
        )
        root.addView(enableRow)
        root.addView(autoRow)

        root.addView(makeFieldLabel(R.string.webdav_server_url))
        val urlInput = makeInput(
            R.string.webdav_server_url_hint,
            initial.serverUrl,
            InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
        )
        root.addView(urlInput)

        root.addView(makeFieldLabel(R.string.webdav_username))
        val userInput = makeInput(
            R.string.webdav_username_hint,
            initial.username,
            InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
        )
        root.addView(userInput)

        root.addView(makeFieldLabel(R.string.webdav_password))
        val passRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val passInput = EditText(activity).apply {
            setHint(R.string.webdav_password_hint)
            setText(initial.password)
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
            isSingleLine = true
            textSize = 14.5f
            setTextColor(activity.getColor(R.color.ui_text_primary))
            setHintTextColor(activity.getColor(R.color.ui_text_tertiary))
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        }
        var passwordVisible = false
        val togglePassBtn = TextView(activity).apply {
            setText(R.string.webdav_show_password)
            textSize = 12.5f
            setTextColor(UiKit.accentOnSurface(activity, accent))
            setPadding(UiKit.dpInt(activity, 10), UiKit.dpInt(activity, 8), UiKit.dpInt(activity, 4), UiKit.dpInt(activity, 8))
            setOnClickListener {
                passwordVisible = !passwordVisible
                val sel = passInput.selectionEnd
                passInput.inputType = InputType.TYPE_CLASS_TEXT or
                    if (passwordVisible) InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
                    else InputType.TYPE_TEXT_VARIATION_PASSWORD
                passInput.typeface = Typeface.DEFAULT
                if (sel >= 0) passInput.setSelection(sel)
                setText(if (passwordVisible) R.string.webdav_hide_password else R.string.webdav_show_password)
            }
        }
        passRow.addView(passInput)
        passRow.addView(togglePassBtn)
        root.addView(passRow)

        root.addView(makeFieldLabel(R.string.webdav_remote_path))
        val remotePathInput = makeInput(
            R.string.webdav_remote_path_hint,
            initial.remotePath.ifBlank { WebDavConfig.DEFAULT_REMOTE_PATH },
            InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
        )
        root.addView(remotePathInput)

        // Compact action buttons row (Test + Sync Now)
        val actionRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = UiKit.dpInt(activity, 14) }
        }
        val btnTest = Button(activity, null, 0).apply {
            setText(R.string.webdav_test_connection)
            textSize = 13.5f
            isAllCaps = false
            minHeight = UiKit.dpInt(activity, 40)
            UiKit.styleTonalAccentButton(this, accent)
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginEnd = UiKit.dpInt(activity, 8)
            }
        }
        val btnSyncNow = Button(activity, null, 0).apply {
            setText(R.string.webdav_sync_now)
            textSize = 13.5f
            isAllCaps = false
            minHeight = UiKit.dpInt(activity, 40)
            UiKit.styleTonalAccentButton(this, accent)
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        }
        actionRow.addView(btnTest)
        actionRow.addView(btnSyncNow)
        root.addView(actionRow)

        val statusView = TextView(activity).apply {
            textSize = 12.5f
            setTextColor(activity.getColor(R.color.ui_text_secondary))
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = UiKit.dpInt(activity, 10) }
        }
        root.addView(statusView)

        val scroll = ScrollView(activity).apply {
            addView(root)
        }

        fun currentDraftConfig(): WebDavConfig = WebDavConfig(
            enabled = switchEnable.isChecked,
            autoSync = switchAuto.isChecked,
            serverUrl = urlInput.text?.toString().orEmpty().trim(),
            username = userInput.text?.toString().orEmpty().trim(),
            password = passInput.text?.toString().orEmpty(),
            remotePath = remotePathInput.text?.toString().orEmpty().trim()
                .ifBlank { WebDavConfig.DEFAULT_REMOTE_PATH },
            lastSyncTimeMs = initial.lastSyncTimeMs
        )

        var activeJob: Job? = null
        fun setBusy(busy: Boolean) {
            btnTest.isEnabled = !busy
            btnSyncNow.isEnabled = !busy
            urlInput.isEnabled = !busy
            userInput.isEnabled = !busy
            passInput.isEnabled = !busy
            remotePathInput.isEnabled = !busy
            switchEnable.isEnabled = !busy
            switchAuto.isEnabled = !busy
        }

        fun showStatus(text: String, isError: Boolean = false) {
            statusView.text = text
            statusView.setTextColor(
                activity.getColor(if (isError) R.color.tone_danger_fg else R.color.ui_text_secondary)
            )
            statusView.visibility = View.VISIBLE
        }

        val builder = AlertDialog.Builder(activity)
            .setTitle(R.string.settings_webdav_sync)
            .setView(scroll)
            .setPositiveButton(R.string.webdav_save, null)
            .setNegativeButton(R.string.cancel, null)
        if (initial.isConfigured) {
            builder.setNeutralButton(R.string.webdav_clear, null)
        }

        val dlg = builder.create()
        dlg.setOnDismissListener {
            activeJob?.cancel()
            activeJob = null
        }

        btnTest.setOnClickListener {
            val draft = currentDraftConfig()
            if (!draft.isConfigured) {
                showStatus(activity.getString(R.string.webdav_error_missing_url), isError = true)
                return@setOnClickListener
            }
            setBusy(true)
            showStatus(activity.getString(R.string.webdav_testing))
            activeJob = scope.launch {
                val err = withContext(Dispatchers.IO) {
                    try {
                        WebDavSaveSync.testConnection(draft)
                        null
                    } catch (t: Throwable) {
                        t.message ?: t.javaClass.simpleName
                    }
                }
                if (activity.isFinishing || activity.isDestroyed || !dlg.isShowing) return@launch
                setBusy(false)
                if (err == null) {
                    showStatus(activity.getString(R.string.webdav_test_ok))
                } else {
                    showStatus(activity.getString(R.string.webdav_test_failed, err), isError = true)
                }
            }
        }

        btnSyncNow.setOnClickListener {
            val draft = currentDraftConfig()
            if (!draft.isConfigured) {
                showStatus(activity.getString(R.string.webdav_error_missing_url), isError = true)
                return@setOnClickListener
            }
            if (GameCatalog.isGameProcessRunning(activity)) {
                showStatus(activity.getString(R.string.webdav_error_game_running), isError = true)
                return@setOnClickListener
            }
            WebDavSaveSync.saveConfig(activity, draft)
            onConfigChanged()
            setBusy(true)
            showStatus(activity.getString(R.string.webdav_syncing))
            activeJob = scope.launch {
                val result = withContext(Dispatchers.IO) {
                    try {
                        Result.success(
                            WebDavSaveSync.syncAll(
                                context = activity.applicationContext,
                                mode = WebDavSaveSync.Mode.TWO_WAY,
                                configOverride = draft
                            )
                        )
                    } catch (t: Throwable) {
                        Result.failure(t)
                    }
                }
                if (activity.isFinishing || activity.isDestroyed || !dlg.isShowing) return@launch
                setBusy(false)
                result.fold(
                    onSuccess = { summary ->
                        val msg = formatSummary(activity, summary)
                        showStatus(msg)
                        onConfigChanged()
                    },
                    onFailure = { err ->
                        showStatus(
                            activity.getString(R.string.webdav_sync_failed, err.message ?: err.javaClass.simpleName),
                            isError = true
                        )
                    }
                )
            }
        }

        dlg.show()
        UiKit.tintAlertDialog(dlg, accent)
        onTrackDialog(dlg)

        dlg.getButton(AlertDialog.BUTTON_POSITIVE)?.setOnClickListener {
            val draft = currentDraftConfig()
            if (draft.enabled && !draft.isConfigured) {
                showStatus(activity.getString(R.string.webdav_error_missing_url), isError = true)
                return@setOnClickListener
            }
            if (!draft.isConfigured) {
                WebDavSaveSync.clearConfig(activity)
            } else {
                WebDavSaveSync.saveConfig(activity, draft)
            }
            onConfigChanged()
            dlg.dismiss()
        }

        dlg.getButton(AlertDialog.BUTTON_NEUTRAL)?.let { clearBtn ->
            clearBtn.setTextColor(activity.getColor(R.color.tone_danger_fg))
            clearBtn.setOnClickListener {
                activeJob?.cancel()
                WebDavSaveSync.clearConfig(activity)
                onConfigChanged()
                dlg.dismiss()
            }
        }
    }

    fun formatSummary(activity: Activity, summary: WebDavSaveSync.Summary): String {
        if (summary.pulled == 0 && summary.pushed == 0 && summary.conflicts == 0) {
            return activity.getString(R.string.webdav_sync_up_to_date)
        }
        return if (summary.conflicts > 0) {
            activity.getString(
                R.string.webdav_sync_result_conflicts,
                summary.pulled,
                summary.pushed,
                summary.conflicts
            )
        } else {
            activity.getString(R.string.webdav_sync_result, summary.pulled, summary.pushed)
        }
    }

    /**
     * Runs a quick pre-launch two-way WebDAV sync for [saveDir] with a minimalist cancellable
     * progress dialog ("Skip" launches immediately). Never blocks offline play.
     */
    fun syncBeforeLaunch(
        activity: Activity,
        saveDir: File,
        onReady: () -> Unit
    ) {
        val config = WebDavSaveSync.loadConfig(activity)
        if (!config.isAutoSyncActive) {
            onReady()
            return
        }
        if (activity.isFinishing || activity.isDestroyed) {
            onReady()
            return
        }
        var cancelled = false
        var launched = false
        fun proceed() {
            if (launched) return
            launched = true
            onReady()
        }

        val dlg = AlertDialog.Builder(activity)
            .setMessage(R.string.webdav_syncing)
            .setNegativeButton(R.string.webdav_skip_launch_sync) { _, _ ->
                cancelled = true
                proceed()
            }
            .setCancelable(true)
            .setOnCancelListener {
                cancelled = true
                proceed()
            }
            .create()
        dlg.show()
        UiKit.tintAlertDialog(dlg, UiKit.primaryColor(activity))
        CustomPalette.applyToDialog(dlg)

        val appCtx = activity.applicationContext
        Thread({
            try {
                WebDavSaveSync.syncGame(
                    context = appCtx,
                    saveDir = saveDir,
                    mode = WebDavSaveSync.Mode.TWO_WAY,
                    configOverride = config,
                    isCancelled = { cancelled }
                )
            } catch (_: Throwable) {
            } finally {
                activity.runOnUiThread {
                    if (!activity.isFinishing && !activity.isDestroyed && dlg.isShowing) {
                        try {
                            dlg.dismiss()
                        } catch (_: Throwable) {
                        }
                    }
                    proceed()
                }
            }
        }, "AliceHub-PreLaunchSync").start()
    }
}
