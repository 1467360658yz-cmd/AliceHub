package io.github.kichikuou.xsystem4

import android.app.AlertDialog
import android.app.Dialog
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.os.Bundle
import android.text.InputType
import android.view.MenuItem
import android.view.View
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import java.io.File

/**
 * Dedicated secondary page for managing Rance 10 MOD UID files
 * (AsraTest.ini and AsraBound.ini) for a selected game directory.
 */
class Rance10UidManagerActivity : ThemedActivity(), GameAccentHost {
    companion object {
        const val EXTRA_GAME_PATH = "EXTRA_UID_GAME_PATH"
        const val EXTRA_GAME_ID = "EXTRA_UID_GAME_ID"

        private const val STATE_GAME_PATH = "STATE_UID_GAME_PATH"
        private const val STATE_GAME_ID = "STATE_UID_GAME_ID"
    }

    private lateinit var gameDir: File
    private var gameId: String = GameCatalog.ID_RANCE10
    private var accentColor: Int = 0
    private var appliedAccentColor: Int? = null
    private val trackedDialogs = mutableListOf<Dialog>()

    override fun activeGameAccentColor(): Int? = accentColor.takeIf { it != 0 }

    private fun <T : Dialog> trackDialog(dlg: T): T {
        HighRefreshRate.apply(dlg)
        if (dlg is AlertDialog && accentColor != 0) {
            UiKit.tintAlertDialog(dlg, accentColor)
        }
        trackedDialogs.removeAll { !it.isShowing }
        trackedDialogs.add(dlg)
        return dlg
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

    private fun isModTaskBusy(): Boolean {
        val list = LauncherActivity.obtainGameList(this)
        return list.installState is InstallState.Installing || list.isRestoringMod
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_rance10_uid_manager)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        val rawPath = savedInstanceState?.getString(STATE_GAME_PATH)?.takeIf { it.isNotBlank() }
            ?: intent.getStringExtra(EXTRA_GAME_PATH)?.takeIf { it.isNotBlank() }
        if (rawPath == null) {
            finish()
            return
        }
        gameDir = File(AppStorage.resolveGamePath(this, rawPath))
        gameId = savedInstanceState?.getString(STATE_GAME_ID)?.takeIf { it.isNotBlank() }
            ?: intent.getStringExtra(EXTRA_GAME_ID)?.takeIf { it.isNotBlank() }
            ?: GameCatalog.ID_RANCE10

        accentColor = UiKit.resolveGameAccentColor(
            context = this,
            gameId = gameId,
            gameDir = gameDir,
            dirName = gameDir.name
        )
        title = getString(R.string.mod_mgr_uid_title)

        findViewById<View>(R.id.btn_uid_mgr_copy).setOnClickListener {
            copyCurrentUid()
        }
        findViewById<View>(R.id.btn_uid_mgr_edit).setOnClickListener {
            showEditUidDialog()
        }
        findViewById<View>(R.id.btn_uid_mgr_generate).setOnClickListener {
            onGenerateUidClicked()
        }
        findViewById<View>(R.id.btn_uid_mgr_reset_bind).setOnClickListener {
            onResetUidBindClicked()
        }
        findViewById<View>(R.id.btn_uid_mgr_clear).setOnClickListener {
            confirmClearUid()
        }

        applyThemeAccent()
        updateUi()
    }

    override fun onPostCreate(savedInstanceState: Bundle?) {
        super.onPostCreate(savedInstanceState)
        appliedAccentColor = null
        applyThemeAccent()
    }

    override fun onResume() {
        super.onResume()
        updateUi()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        if (::gameDir.isInitialized) {
            outState.putString(STATE_GAME_PATH, gameDir.path)
        }
        outState.putString(STATE_GAME_ID, gameId)
    }

    override fun onDestroy() {
        dismissTrackedDialogs()
        super.onDestroy()
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            finish()
            return true
        }
        return super.onOptionsItemSelected(item)
    }

    private fun applyThemeAccent() {
        if (accentColor == 0 || appliedAccentColor == accentColor) return
        appliedAccentColor = accentColor
        findViewById<View>(R.id.uid_mgr_status_card)?.background =
            UiKit.accentCard(this, accentColor, R.dimen.ui_radius_card, clickable = false)
        findViewById<Button>(R.id.btn_uid_mgr_copy)?.let {
            UiKit.styleFilledAccentButton(it, accentColor)
        }
        for (id in intArrayOf(
            R.id.btn_uid_mgr_edit,
            R.id.btn_uid_mgr_generate,
            R.id.btn_uid_mgr_reset_bind
        )) {
            findViewById<Button>(id)?.let { UiKit.styleTonalAccentButton(it, accentColor) }
        }
    }

    private fun updateUi() {
        if (!::gameDir.isInitialized) return
        val isBusy = isModTaskBusy()
        val state = Rance10UidManager.readState(gameDir)

        findViewById<TextView>(R.id.uid_mgr_dir_label).text =
            getString(R.string.save_manager_current_dir, gameDir.name)

        findViewById<TextView>(R.id.uid_mgr_value).text = when {
            state.isLaunchConfigConflict -> getString(R.string.mod_mgr_uid_conflict)
            state.uid != null -> getString(R.string.mod_mgr_uid_value_format, state.uid)
            state.isMalformedUidFile -> getString(R.string.mod_mgr_uid_malformed)
            else -> getString(R.string.mod_mgr_uid_unset)
        }
        findViewById<TextView>(R.id.uid_mgr_status).text = when {
            state.isBoundLocally -> getString(R.string.mod_mgr_uid_bind_cached, state.boundUid ?: "")
            state.boundUid != null -> getString(R.string.mod_mgr_uid_bind_mismatch, state.boundUid)
            else -> getString(R.string.mod_mgr_uid_bind_none)
        }

        findViewById<Button>(R.id.btn_uid_mgr_copy).isEnabled = state.uid != null
        findViewById<Button>(R.id.btn_uid_mgr_edit).isEnabled = !isBusy && !state.isLaunchConfigConflict
        findViewById<Button>(R.id.btn_uid_mgr_generate).isEnabled = !isBusy && !state.isLaunchConfigConflict
        findViewById<Button>(R.id.btn_uid_mgr_reset_bind).isEnabled = !isBusy && state.hasBoundFile
        findViewById<Button>(R.id.btn_uid_mgr_clear).isEnabled =
            !isBusy && !state.isLaunchConfigConflict && (state.hasUidFile || state.hasBoundFile)
    }

    private fun copyCurrentUid() {
        val uid = Rance10UidManager.readState(gameDir).uid ?: return
        val cm = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
        cm?.setPrimaryClip(ClipData.newPlainText("Rance 10 MOD UID", uid))
        Toast.makeText(this, getString(R.string.mod_mgr_uid_copied_toast, uid), Toast.LENGTH_SHORT).show()
    }

    private fun handleUidWriteResult(result: Rance10UidWriteResult, successMessage: (Rance10UidState) -> String) {
        when (result) {
            is Rance10UidWriteResult.Success -> {
                updateUi()
                Toast.makeText(this, successMessage(result.state), Toast.LENGTH_SHORT).show()
            }
            Rance10UidWriteResult.InvalidUid -> {
                Toast.makeText(this, R.string.mod_mgr_uid_invalid_toast, Toast.LENGTH_SHORT).show()
            }
            Rance10UidWriteResult.LaunchConfigConflict -> {
                updateUi()
                Toast.makeText(this, R.string.mod_mgr_uid_conflict_toast, Toast.LENGTH_LONG).show()
            }
            is Rance10UidWriteResult.IoFailure -> {
                updateUi()
                Toast.makeText(this, R.string.error, Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun showEditUidDialog() {
        if (isModTaskBusy()) return
        val state = Rance10UidManager.readState(gameDir)
        if (state.isLaunchConfigConflict) {
            Toast.makeText(this, R.string.mod_mgr_uid_conflict_toast, Toast.LENGTH_LONG).show()
            return
        }
        val padH = UiKit.dpInt(this, 20)
        val padV = UiKit.dpInt(this, 8)
        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(padH, padV, padH, padV)
        }
        val input = EditText(this).apply {
            hint = getString(R.string.mod_mgr_uid_edit_hint)
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            isSingleLine = true
            setText(state.uid.orEmpty())
            setSelection(text?.length ?: 0)
        }
        container.addView(input)

        val dlg = AlertDialog.Builder(this)
            .setTitle(R.string.mod_mgr_uid_edit_title)
            .setMessage(R.string.mod_mgr_uid_edit_message)
            .setView(container)
            .setPositiveButton(R.string.ok, null)
            .setNegativeButton(R.string.cancel, null)
            .show()
        trackDialog(dlg)
        dlg.getButton(AlertDialog.BUTTON_POSITIVE)?.setOnClickListener {
            val raw = input.text?.toString().orEmpty()
            val normalized = Rance10UidManager.normalizeUidInput(raw)
            if (normalized == null) {
                input.error = getString(R.string.mod_mgr_uid_invalid_toast)
                return@setOnClickListener
            }
            dlg.dismiss()
            ensureGameNotRunning(this) {
                val res = Rance10UidManager.writeUid(gameDir, normalized)
                handleUidWriteResult(res) { st ->
                    getString(R.string.mod_mgr_uid_saved_toast, st.uid ?: normalized)
                }
            }
        }
    }

    private fun onGenerateUidClicked() {
        if (isModTaskBusy()) return
        val state = Rance10UidManager.readState(gameDir)
        if (state.isLaunchConfigConflict) {
            Toast.makeText(this, R.string.mod_mgr_uid_conflict_toast, Toast.LENGTH_LONG).show()
            return
        }
        val doGenerate = {
            ensureGameNotRunning(this) {
                val res = Rance10UidManager.generateAndWriteUid(gameDir)
                handleUidWriteResult(res) { st ->
                    getString(R.string.mod_mgr_uid_generated_toast, st.uid.orEmpty())
                }
            }
        }
        if (state.uid != null) {
            trackDialog(
                AlertDialog.Builder(this)
                    .setTitle(R.string.mod_mgr_uid_btn_generate)
                    .setMessage(getString(R.string.mod_mgr_uid_generate_confirm, state.uid))
                    .setPositiveButton(R.string.ok) { _, _ -> doGenerate() }
                    .setNegativeButton(R.string.cancel, null)
                    .show()
            )
        } else {
            doGenerate()
        }
    }

    private fun onResetUidBindClicked() {
        if (isModTaskBusy()) return
        val state = Rance10UidManager.readState(gameDir)
        if (!state.hasBoundFile) return
        ensureGameNotRunning(this) {
            val res = Rance10UidManager.clearBoundCache(gameDir)
            handleUidWriteResult(res) { getString(R.string.mod_mgr_uid_bind_reset_toast) }
        }
    }

    private fun confirmClearUid() {
        if (isModTaskBusy()) return
        val state = Rance10UidManager.readState(gameDir)
        if (state.isLaunchConfigConflict) {
            Toast.makeText(this, R.string.mod_mgr_uid_conflict_toast, Toast.LENGTH_LONG).show()
            return
        }
        if (!state.hasUidFile && !state.hasBoundFile) return
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.mod_mgr_uid_btn_clear)
                .setMessage(R.string.mod_mgr_uid_clear_confirm)
                .setPositiveButton(R.string.ok) { _, _ ->
                    ensureGameNotRunning(this) {
                        val res = Rance10UidManager.clearUid(gameDir)
                        handleUidWriteResult(res) { getString(R.string.mod_mgr_uid_cleared_toast) }
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }
}
