package io.github.kichikuou.xsystem4

import android.app.AlertDialog
import android.app.Dialog
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.res.ColorStateList
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.net.Uri
import android.os.Bundle
import android.text.SpannableStringBuilder
import android.text.Spanned
import android.text.TextUtils
import android.text.style.ForegroundColorSpan
import android.text.style.StyleSpan
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.MenuItem
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.view.ViewTreeObserver
import android.view.Window
import android.view.WindowManager
import android.view.animation.AccelerateInterpolator
import android.view.animation.DecelerateInterpolator
import android.widget.Button
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.RadioGroup
import android.widget.LinearLayout
import android.widget.ScrollView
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
import java.io.File

class SettingsActivity : ThemedActivity() {

    private companion object {
        const val RECENT_SHARED_REPORT_PROTECT_MS = 3_600_000L
        const val SETTINGS_LINK_DIR_REQ = 41
        private const val STATE_MANUAL_PERMISSION = "manual_storage_permission"
        private const val STATE_PENDING_LINK_PERMISSION = "STATE_PENDING_LINK_PERMISSION"
        private const val STATE_PENDING_PUBLIC_DIR_PERMISSION = "STATE_PENDING_PUBLIC_DIR_PERMISSION"
    }

    private data class CacheScanResult(
        val routineTargets: List<File>,
        val routineBytes: Long,
        val resumableTargets: List<File>,
        val resumableBytes: Long
    ) {
        val totalBytes: Long get() = routineBytes + resumableBytes
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var cacheScanJob: kotlinx.coroutines.Job? = null
    private var skipInitialResumeRefresh: Boolean = false
    private var clearingCache: Boolean = false
    private var scanningCacheForClear: Boolean = false
    private var pendingManualMigration = false
    private var pendingLinkAfterStoragePermission: Boolean = false
    private var pendingPublicStorageDirectoryAfterPermission: Boolean = false
    private val trackedDialogs = mutableListOf<Dialog>()

    private fun <T : Dialog> trackDialog(dlg: T, applyCustomTheme: Boolean = true): T {
        trackedDialogs.removeAll { !it.isShowing }
        trackedDialogs.add(dlg)
        HighRefreshRate.apply(dlg)
        if (applyCustomTheme) {
            CustomPalette.applyToDialog(dlg)
        }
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

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        pendingManualMigration = savedInstanceState?.getBoolean(STATE_MANUAL_PERMISSION) == true
        pendingLinkAfterStoragePermission = savedInstanceState?.getBoolean(STATE_PENDING_LINK_PERMISSION) == true
        pendingPublicStorageDirectoryAfterPermission =
            savedInstanceState?.getBoolean(STATE_PENDING_PUBLIC_DIR_PERMISSION) == true
        setContentView(R.layout.activity_settings)
        HighRefreshRate.preferSmoothScrolling(findViewById(R.id.settings_scroll_view))
        actionBar?.setDisplayHomeAsUpEnabled(true)

        findViewById<View>(R.id.settings_appearance_card).clipToOutline = true
        findViewById<View>(R.id.settings_storage_card).clipToOutline = true
        findViewById<View>(R.id.settings_controls_card).clipToOutline = true
        findViewById<View>(R.id.settings_about_card).clipToOutline = true

        val accent = UiKit.primaryColor(this)
        findViewById<ImageView>(R.id.icon_settings_theme)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_theme, accent))
        findViewById<ImageView>(R.id.icon_settings_palette)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_palette, accent))
        findViewById<ImageView>(R.id.icon_settings_language)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_language, accent))
        findViewById<ImageView>(R.id.icon_settings_game_sort)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_sort, accent))
        findViewById<ImageView>(R.id.icon_settings_default_home)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_home, accent))
        findViewById<ImageView>(R.id.icon_settings_privacy)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_privacy_lock, accent))
        findViewById<ImageView>(R.id.icon_settings_online)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_cloud_download, accent))
        findViewById<ImageView>(R.id.icon_settings_updates)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_download, accent))
        findViewById<ImageView>(R.id.icon_settings_check_update_now)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_refresh, accent))
        findViewById<ImageView>(R.id.icon_settings_download_concurrency)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_download_concurrency, accent))
        findViewById<ImageView>(R.id.icon_settings_target_fps)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_tune, accent))
        findViewById<ImageView>(R.id.icon_settings_keep_screen_on)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_keep_screen_on, accent))
        findViewById<ImageView>(R.id.icon_settings_gamepad)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_gamepad, accent))
        findViewById<ImageView>(R.id.icon_settings_clear_cache)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_clear_cache, accent))
        findViewById<ImageView>(R.id.icon_settings_storage)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_folder_open, accent))
        findViewById<ImageView>(R.id.icon_settings_linked_paths)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_folder_open, accent))
        findViewById<ImageView>(R.id.icon_settings_webdav)
            .setImageDrawable(UiKit.tonalIcon(this, R.drawable.ic_cloud_sync, accent))

        UiKit.tintSwitch(findViewById(R.id.switch_online_install), accent)
        UiKit.tintSwitch(findViewById(R.id.switch_updates), accent)
        UiKit.tintSwitch(findViewById(R.id.switch_settings_keep_screen_on), accent)

        val btnErrorLog = findViewById<Button>(R.id.btn_settings_error_log)
        val btnDeveloper = findViewById<Button>(R.id.btn_settings_developer)
        val btnAbout = findViewById<Button>(R.id.btn_settings_about)
        UiKit.styleActionRow(btnErrorLog, R.drawable.ic_error_report, accent)
        UiKit.styleActionRow(btnDeveloper, R.drawable.ic_developer_mode, accent)
        UiKit.styleActionRow(btnAbout, R.drawable.ic_info, accent)

        findViewById<View>(R.id.row_settings_theme).setOnClickListener {
            showThemeDialog()
        }
        findViewById<View>(R.id.row_settings_palette).setOnClickListener { clickedView ->
            showCustomPaletteDialog(clickedView)
        }
        findViewById<View>(R.id.row_settings_language).setOnClickListener {
            showLanguageDialog()
        }
        findViewById<View>(R.id.row_settings_game_sort).setOnClickListener {
            showGameSortDialog()
        }
        findViewById<View>(R.id.row_settings_default_home).setOnClickListener {
            showDefaultHomeDialog()
        }
        findViewById<View>(R.id.row_settings_privacy).setOnClickListener {
            PrivacySettingsDialog.show(
                activity = this,
                onChanged = { refreshPrivacyLabel() },
                onTrackDialog = { trackDialog(it) }
            )
        }
        findViewById<View>(R.id.row_settings_online_install).setOnClickListener {
            onOnlineInstallClicked()
        }
        findViewById<View>(R.id.row_settings_updates).setOnClickListener {
            AppSettings.setUpdateCheckEnabled(this, !AppSettings.isUpdateCheckEnabled(this))
            refreshSettingsUi()
        }
        findViewById<View>(R.id.row_settings_check_update_now).setOnClickListener {
            val cached = AppUpdater.getAvailableRelease()
            if (cached != null) {
                AppUpdater.showUpdateDialog(this, cached)
            } else {
                AppUpdater.checkManually(this) {
                    refreshUpdateNowLabel()
                }
            }
        }
        findViewById<View>(R.id.row_settings_download_concurrency).setOnClickListener {
            showDownloadConcurrencyDialog()
        }
        findViewById<View>(R.id.row_settings_target_fps).setOnClickListener {
            if (isFinishing || isDestroyed) return@setOnClickListener
            trackDialog(targetFpsPicker(this) { bindTargetFps(it.targetFps) }.show())
        }
        findViewById<View>(R.id.row_settings_keep_screen_on).setOnClickListener {
            val saved = DeveloperConfig.update(this) { current -> current.copy(keepScreenOn = !current.keepScreenOn) }
            findViewById<Switch>(R.id.switch_settings_keep_screen_on).isChecked = saved.keepScreenOn
        }
        findViewById<View>(R.id.row_settings_gamepad).setOnClickListener {
            startActivity(Intent(this, GamepadSettingsActivity::class.java))
        }
        findViewById<View>(R.id.row_settings_clear_cache).setOnClickListener {
            onClearCacheClicked()
        }
        findViewById<View>(R.id.row_settings_storage).setOnClickListener {
            showStorageLocationDialog()
        }
        findViewById<View>(R.id.row_settings_linked_paths).setOnClickListener {
            showLinkedPathsManagerDialog()
        }
        findViewById<View>(R.id.row_settings_webdav).setOnClickListener {
            startActivity(Intent(this, SaveSyncSettingsActivity::class.java))
        }
        btnErrorLog.setOnClickListener {
            ErrorReportKit.showLatestErrorLogAsync(this) { trackDialog(it) }
        }
        btnDeveloper.setOnClickListener {
            startActivity(Intent(this, DeveloperSettingsActivity::class.java))
        }
        btnAbout.setOnClickListener {
            startActivity(Intent(this, AboutActivity::class.java))
        }

        refreshSettingsUi()
        skipInitialResumeRefresh = true
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putBoolean(STATE_MANUAL_PERMISSION, pendingManualMigration)
        outState.putBoolean(STATE_PENDING_LINK_PERMISSION, pendingLinkAfterStoragePermission)
        outState.putBoolean(STATE_PENDING_PUBLIC_DIR_PERMISSION, pendingPublicStorageDirectoryAfterPermission)
    }

    override fun onResume() {
        super.onResume()
        if (skipInitialResumeRefresh) {
            skipInitialResumeRefresh = false
        } else {
            refreshSettingsUi()
        }
        if (pendingPublicStorageDirectoryAfterPermission && AppStorage.hasPermission(this)) {
            pendingPublicStorageDirectoryAfterPermission = false
            refreshStorageLabel()
            showPublicStorageDirectoryDialog()
            return
        }
        if (!SharedStorageMigration.attach(this, ::refreshStorageLabel)) {
            SharedStorageMigration.showPendingFailureNotice(this)
        }
        AppUpdater.resumePendingInstall(this)
    }

    override fun onRequestPermissionsResult(code: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(code, permissions, grantResults)
        if (code == STORAGE_PERMISSION_REQUEST) {
            if (pendingManualMigration) {
                pendingManualMigration = false
                if (AppStorage.hasPermission(this)) showManualStorageMigration()
                else Toast.makeText(this, R.string.manual_storage_unavailable, Toast.LENGTH_LONG).show()
            } else if (pendingLinkAfterStoragePermission) {
                pendingLinkAfterStoragePermission = false
                refreshStorageLabel()
                if (AppStorage.hasPermission(this)) {
                    startDirectPathLinkFlow()
                }
            } else if (pendingPublicStorageDirectoryAfterPermission) {
                pendingPublicStorageDirectoryAfterPermission = false
                refreshStorageLabel()
                if (AppStorage.hasPermission(this)) {
                    showPublicStorageDirectoryDialog()
                }
            } else {
                applyStoragePermission()
            }
        }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == STORAGE_PERMISSION_REQUEST) {
            if (pendingManualMigration) {
                pendingManualMigration = false
                if (AppStorage.hasPermission(this)) showManualStorageMigration()
                else Toast.makeText(this, R.string.manual_storage_unavailable, Toast.LENGTH_LONG).show()
            } else if (pendingLinkAfterStoragePermission) {
                pendingLinkAfterStoragePermission = false
                refreshStorageLabel()
                if (AppStorage.hasPermission(this)) {
                    startDirectPathLinkFlow()
                }
            } else if (pendingPublicStorageDirectoryAfterPermission) {
                pendingPublicStorageDirectoryAfterPermission = false
                refreshStorageLabel()
                if (AppStorage.hasPermission(this)) {
                    showPublicStorageDirectoryDialog()
                }
            } else {
                applyStoragePermission()
            }
            return
        }
        if (requestCode == SETTINGS_LINK_DIR_REQ && resultCode == RESULT_OK) {
            val uri = data?.data ?: return
            LinkedPathUi.handlePickedTreeUri(
                activity = this,
                uri = uri,
                onResolvedDir = { dir -> linkExternalDirectory(dir) },
                onTrackDialog = { trackDialog(it) }
            )
            return
        }
        if (requestCode == PublicStorageDirectoryUi.REQUEST_CODE && resultCode == RESULT_OK) {
            val uri = data?.data ?: return
            PublicStorageDirectoryUi.handlePickedTreeUri(
                activity = this,
                uri = uri,
                onTrackDialog = { trackDialog(it) },
                onApplied = {
                    AppSettings.setPublicStorage(this, true)
                    refreshStorageLabel()
                    applyStoragePermission()
                }
            )
        }
    }

    private fun refreshLinkedPathsLabel() {
        val count = LinkedGameStorage.getEntries(this).size
        findViewById<TextView>(R.id.value_settings_linked_paths)?.text = if (count == 0) {
            getString(R.string.settings_linked_paths_none)
        } else {
            getString(R.string.settings_linked_paths_count, count)
        }
    }

    private fun refreshWebDavLabel() {
        val cfg = WebDavSaveSync.loadConfigSummary(this)
        val stateLabel = when {
            !cfg.isConfigured -> getString(R.string.webdav_status_off)
            !cfg.enabled -> getString(R.string.webdav_status_disabled)
            cfg.autoSync -> getString(R.string.webdav_status_auto)
            else -> getString(R.string.webdav_status_manual)
        }
        val label = if (cfg.isConfigured) "${cfg.protocol.displayName} · $stateLabel" else stateLabel
        findViewById<TextView>(R.id.value_settings_webdav)?.text = label
    }

    private fun startDirectPathLinkFlow() {
        LinkedPathUi.showLinkPathChooser(
            activity = this,
            treePickerReqCode = SETTINGS_LINK_DIR_REQ,
            onPermissionRequested = { pendingLinkAfterStoragePermission = true },
            onManualPathSelected = { dir -> linkExternalDirectory(dir) },
            onTrackDialog = { trackDialog(it) }
        )
    }

    private fun linkExternalDirectory(dir: File) {
        val gameList = LauncherActivity.obtainGameList(this, refresh = false)
        gameList.linkDirectoryAsync(dir = dir) { result ->
            if (isFinishing || isDestroyed) return@linkDirectoryAsync
            refreshLinkedPathsLabel()
            LinkedPathUi.showLinkResultFeedback(
                activity = this,
                result = result,
                onPermissionRequested = { pendingLinkAfterStoragePermission = true },
                onTrackDialog = { trackDialog(it) }
            )
        }
    }

    private fun showLinkedPathsManagerDialog() {
        val entries = LinkedGameStorage.getEntries(this)
        if (entries.isEmpty()) {
            trackDialog(
                AlertDialog.Builder(this)
                    .setTitle(R.string.settings_linked_paths)
                    .setMessage(R.string.linked_paths_manager_empty)
                    .setPositiveButton(R.string.linked_paths_add_btn) { _, _ ->
                        startDirectPathLinkFlow()
                    }
                    .setNegativeButton(R.string.cancel, null)
                    .show()
            )
            return
        }

        val labels = Array(entries.size) { idx ->
            val e = entries[idx]
            val typeTag = getString(
                if (e.type == LinkedEntryType.LIBRARY) R.string.linked_path_type_library
                else R.string.linked_path_type_game
            )
            val mounted = File(e.path).isDirectory
            val prefix = if (mounted) {
                "[$typeTag]"
            } else {
                "[$typeTag · ${getString(R.string.linked_path_unmounted)}]"
            }
            "$prefix ${e.path}"
        }
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.settings_linked_paths)
                .setItems(labels) { _, which ->
                    val target = entries.getOrNull(which) ?: return@setItems
                    confirmRemoveLinkedPathEntry(target)
                }
                .setPositiveButton(R.string.linked_paths_add_btn) { _, _ ->
                    startDirectPathLinkFlow()
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun confirmRemoveLinkedPathEntry(entry: LinkedPathEntry) {
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.linked_path_remove_confirm_title)
                .setMessage(getString(R.string.linked_path_remove_confirm_msg, entry.path))
                .setPositiveButton(R.string.ok) { _, _ ->
                    LauncherActivity.obtainGameList(this, refresh = false)
                        .removeLinkedEntry(entry.path, entry.type)
                    refreshLinkedPathsLabel()
                    Toast.makeText(this, R.string.unlink_game_done_toast, Toast.LENGTH_SHORT).show()
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun applyStoragePermission() {
        refreshStorageLabel()
        if (!LauncherActivity.showStorageMigration(this, retry = true, onComplete = ::refreshStorageLabel)) {
            ErrorReportKit.markExistingCrashesSeen(this)
            val appCtx = applicationContext
            scope.launch(Dispatchers.IO) {
                AppStorage.ensureNoMediaForPublicStorage(appCtx)
                AppStorage.backfillNoMediaIfNeeded(appCtx)
            }
        }
    }

    private fun refreshStorageLabel() {
        val label = when {
            !AppSettings.prefersPublicStorage(this) -> R.string.storage_location_private
            !AppStorage.hasPermission(this) -> R.string.storage_location_pending
            else -> R.string.storage_location_public
        }
        findViewById<TextView>(R.id.value_settings_storage).setText(label)
        findViewById<TextView>(R.id.subtitle_settings_storage)?.text = AppStorage.activeDisplayPath(this)
    }

    private fun showStorageLocationDialog() {
        if (isFinishing || isDestroyed) return
        var dialog: AlertDialog? = null
        val options = createStorageOptions(
            AppSettings.prefersPublicStorage(this),
            onEditPublicDirectory = {
                dialog?.dismiss()
                showPublicStorageDirectoryDialog()
            }
        )
        options.findViewById<RadioGroup>(R.id.storage_options).apply {
            background = null
            setPadding(0, 0, 0, 0)
        }
        options.findViewById<TextView>(R.id.storage_option_public).setText(R.string.storage_option_shared_directory)
        options.findViewById<TextView>(R.id.storage_option_private).setText(R.string.storage_option_app_directory)
        val shown = AlertDialog.Builder(this)
            .setTitle(R.string.storage_location)
            .setNeutralButton(R.string.manual_storage_title) { _, _ -> showManualStorageMigration() }
            .setView(UiKit.dialogContent(this, options))
            .setNegativeButton(R.string.cancel, null)
            .setPositiveButton(R.string.ok) { _, _ ->
                val selected = options.findViewById<RadioGroup>(R.id.storage_options).checkedRadioButtonId
                val usePublic = selected == R.id.storage_option_public
                val wasPublic = AppSettings.prefersPublicStorage(this)
                if (usePublic == wasPublic) {
                    if (usePublic && !AppStorage.hasPermission(this)) {
                        if (PublicStorageDirectoryUi.isStorageRelocationBusyIgnoringGameProcess()) {
                            Toast.makeText(this, R.string.public_storage_directory_busy, Toast.LENGTH_SHORT).show()
                            return@setPositiveButton
                        }
                        ensureGameNotRunning(this) {
                            if (isFinishing || isDestroyed) return@ensureGameNotRunning
                            if (PublicStorageDirectoryUi.isStorageRelocationBusy(this)) {
                                Toast.makeText(this, R.string.public_storage_directory_busy, Toast.LENGTH_SHORT).show()
                                return@ensureGameNotRunning
                            }
                            if (!requestSharedStorageAccess()) applyStoragePermission()
                        }
                    }
                    return@setPositiveButton
                }
                if (PublicStorageDirectoryUi.isStorageRelocationBusyIgnoringGameProcess()) {
                    Toast.makeText(this, R.string.public_storage_directory_busy, Toast.LENGTH_SHORT).show()
                    return@setPositiveButton
                }
                ensureGameNotRunning(this) {
                    if (isFinishing || isDestroyed) return@ensureGameNotRunning
                    if (PublicStorageDirectoryUi.isStorageRelocationBusy(this)) {
                        Toast.makeText(this, R.string.public_storage_directory_busy, Toast.LENGTH_SHORT).show()
                        return@ensureGameNotRunning
                    }
                    AppSettings.setPublicStorage(this, usePublic)
                    refreshStorageLabel()
                    if (usePublic) {
                        if (!requestSharedStorageAccess()) applyStoragePermission()
                    } else {
                        ErrorReportKit.markExistingCrashesSeen(this)
                    }
                }
            }
            .create()
        dialog = shown
        trackDialog(shown)
        shown.show()
    }

    private fun showManualStorageMigration() {
        if (isFinishing || isDestroyed) return
        if (PublicStorageDirectoryUi.isStorageRelocationBusyIgnoringGameProcess() || clearingCache) {
            Toast.makeText(this, R.string.public_storage_directory_busy, Toast.LENGTH_LONG).show()
            return
        }
        if (!AppStorage.hasPermission(this)) {
            pendingManualMigration = requestSharedStorageAccess()
            return
        }
        val directions = arrayOf(getString(R.string.manual_storage_to_public), getString(R.string.manual_storage_to_private))
        trackDialog(AlertDialog.Builder(this)
            .setTitle(R.string.manual_storage_title)
            .setItems(directions) { _, which ->
                if (isFinishing || isDestroyed) return@setItems
                val shared = AppStorage.sharedStoragePath(this)
                val message = getString(R.string.manual_storage_confirm, shared,
                    AppStorage.privateGamesPath(this), AppStorage.privateSavesPath(this))
                trackDialog(AlertDialog.Builder(this)
                    .setTitle(directions[which])
                    .setMessage(message)
                    .setNegativeButton(R.string.cancel, null)
                    .setPositiveButton(R.string.manual_storage_start) { _, _ ->
                        ensureGameNotRunning(this) {
                            if (isFinishing || isDestroyed) return@ensureGameNotRunning
                            if (shared != AppStorage.sharedStoragePath(this) || !AppStorage.hasPermission(this)) {
                                Toast.makeText(this, R.string.manual_storage_unavailable, Toast.LENGTH_LONG).show()
                            } else if (clearingCache || PublicStorageDirectoryUi.isStorageRelocationBusy(this) ||
                                !LauncherActivity.startVerifiedStorageMigration(
                                    this, manualToPublic = which == 0, onComplete = ::refreshStorageLabel
                                )
                            ) {
                                Toast.makeText(this, R.string.public_storage_directory_busy, Toast.LENGTH_LONG).show()
                            }
                        }
                    }.create()).show()
            }
            .setNegativeButton(R.string.cancel, null)
            .create()).show()
    }

    private fun showPublicStorageDirectoryDialog() {
        if (isFinishing || isDestroyed) return
        if (PublicStorageDirectoryUi.isStorageRelocationBusyIgnoringGameProcess()) {
            Toast.makeText(this, R.string.public_storage_directory_busy, Toast.LENGTH_SHORT).show()
            return
        }
        if (!AppStorage.hasPermission(this)) {
            pendingPublicStorageDirectoryAfterPermission = true
            if (!requestSharedStorageAccess()) {
                pendingPublicStorageDirectoryAfterPermission = false
            }
            return
        }
        ensureGameNotRunning(this) {
            if (isFinishing || isDestroyed) return@ensureGameNotRunning
            if (PublicStorageDirectoryUi.isStorageRelocationBusy(this)) {
                Toast.makeText(this, R.string.public_storage_directory_busy, Toast.LENGTH_SHORT).show()
                return@ensureGameNotRunning
            }
            PublicStorageDirectoryUi.showOptions(
                activity = this,
                onTrackDialog = { trackDialog(it) },
                onApplied = {
                    AppSettings.setPublicStorage(this, true)
                    refreshStorageLabel()
                    applyStoragePermission()
                }
            )
        }
    }

    override fun onDestroy() {
        SharedStorageMigration.detach(this)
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

    private fun bindTargetFps(fps: Int) {
        val label = getString(R.string.target_fps_value, fps)
        findViewById<TextView>(R.id.value_settings_target_fps).text = label
        findViewById<View>(R.id.row_settings_target_fps).contentDescription =
            getString(R.string.target_fps_title) + ", " + label
    }

    private fun refreshSettingsUi() {
        val displayConfig = DeveloperConfig.load(this)
        bindTargetFps(displayConfig.targetFps)
        findViewById<Switch>(R.id.switch_settings_keep_screen_on).isChecked = displayConfig.keepScreenOn
        val mode = AppSettings.getThemeMode(this)
        findViewById<TextView>(R.id.value_settings_theme).text = when (mode) {
            AppSettings.THEME_LIGHT -> getString(R.string.theme_light)
            AppSettings.THEME_DARK -> getString(R.string.theme_dark)
            else -> getString(R.string.theme_auto)
        }
        val activePalette = AppSettings.getColorPalette(this)
        findViewById<TextView>(R.id.value_settings_palette)?.let { badge ->
            badge.text = colorPaletteLabel(activePalette)
            UiKit.styleChip(badge, UiKit.Tone.PRIMARY)
        }
        rebuildPaletteStrip(activePalette)
        val sortLabel = gameSortSummaryLabel(AppSettings.getGameSortMode(this))
        findViewById<TextView>(R.id.value_settings_game_sort).text = sortLabel
        findViewById<View>(R.id.row_settings_game_sort).contentDescription =
            getString(R.string.settings_game_sort) + ", " + sortLabel
        val defaultHomeLabel = defaultHomeFilterLabel(AppSettings.getDefaultHomeFilter(this))
        findViewById<TextView>(R.id.value_settings_default_home).text = defaultHomeLabel
        findViewById<View>(R.id.row_settings_default_home).contentDescription =
            getString(R.string.settings_default_home) + ", " + defaultHomeLabel
        refreshPrivacyLabel()
        val lang = AppSettings.getLanguageMode(this)
        findViewById<TextView>(R.id.value_settings_language).text = when (lang) {
            AppSettings.LANG_ZH -> getString(R.string.lang_zh)
            AppSettings.LANG_JA -> getString(R.string.lang_ja)
            AppSettings.LANG_EN -> getString(R.string.lang_en)
            else -> getString(R.string.lang_auto)
        }
        findViewById<Switch>(R.id.switch_online_install).isChecked =
            AppSettings.isOnlineInstallEnabled(this)
        refreshStorageLabel()
        refreshLinkedPathsLabel()
        refreshWebDavLabel()
        findViewById<Switch>(R.id.switch_updates).isChecked = AppSettings.isUpdateCheckEnabled(this)
        refreshUpdateNowLabel()
        val concurrencyLabel = downloadConcurrencyLabel(AppSettings.getDownloadConcurrency(this))
        findViewById<TextView>(R.id.value_settings_download_concurrency).text = concurrencyLabel
        findViewById<View>(R.id.row_settings_download_concurrency).contentDescription =
            getString(R.string.settings_download_concurrency) + ", " + concurrencyLabel
        val gp = GamepadBridge.loadProfile(this, null)
        val connectedPads = GamepadBridge.queryConnectedControllers(this).size
        findViewById<TextView>(R.id.value_settings_gamepad)?.text = when {
            gp.physical.enabled && connectedPads > 0 -> GamepadBridge.tr(this, "已连 ${connectedPads} 手柄", "${connectedPads}台接続", "${connectedPads} Connected")
            gp.virtual.enabled && gp.physical.enabled -> GamepadBridge.tr(this, "全开启", "すべてON", "All ON")
            gp.virtual.enabled -> GamepadBridge.tr(this, "虚拟开", "仮想ON", "Virtual ON")
            gp.physical.enabled -> GamepadBridge.tr(this, "实体开", "物理ON", "Physical ON")
            else -> GamepadBridge.tr(this, "已关闭", "OFF", "OFF")
        }
        refreshCacheSizeAsync()
    }

    private fun refreshPrivacyLabel() {
        val summary = PrivacyPreferences.formatSummary(this)
        findViewById<TextView>(R.id.value_settings_privacy)?.text = summary
        findViewById<View>(R.id.row_settings_privacy)?.contentDescription =
            getString(R.string.settings_privacy) + ", " + summary
    }

    private fun refreshUpdateNowLabel() {
        val tv = findViewById<TextView>(R.id.value_settings_check_update_now) ?: return
        val cached = AppUpdater.getAvailableRelease()
        if (cached != null) {
            tv.text = "${BuildConfig.VERSION_NAME} → ${cached.tag}"
            tv.setTextColor(UiKit.primaryColor(this))
        } else {
            tv.text = BuildConfig.VERSION_NAME
            tv.setTextColor(getColor(R.color.ui_text_secondary))
        }
    }

    private fun refreshCacheSizeAsync() {
        val appCtx = applicationContext
        cacheScanJob?.cancel()
        cacheScanJob = scope.launch {
            val scan = withContext(Dispatchers.IO) {
                scanCacheTargets(appCtx)
            }
            if (isFinishing || isDestroyed) return@launch
            findViewById<TextView>(R.id.value_settings_clear_cache)?.text = formatCacheSize(scan.totalBytes)
        }
    }

    private fun onClearCacheClicked() {
        if (clearingCache || scanningCacheForClear) return
        val gameList = LauncherActivity.obtainGameList(this, refresh = false)
        if (gameList.installState is InstallState.Installing || gameList.isRestoringMod || UncensoredPatchManager.isAnyDownloading() || AppUpdater.isDownloadActive()) {
            Toast.makeText(this, R.string.settings_clear_cache_busy_toast, Toast.LENGTH_SHORT).show()
            return
        }
        scanningCacheForClear = true
        val appCtx = applicationContext
        scope.launch {
            val scan = try {
                withContext(Dispatchers.IO) {
                    scanCacheTargets(appCtx)
                }
            } finally {
                scanningCacheForClear = false
            }
            if (isFinishing || isDestroyed) return@launch
            findViewById<TextView>(R.id.value_settings_clear_cache)?.text = formatCacheSize(scan.totalBytes)
            if (scan.totalBytes <= 0L) {
                Toast.makeText(
                    this@SettingsActivity,
                    R.string.settings_clear_cache_empty_toast,
                    Toast.LENGTH_SHORT
                ).show()
                return@launch
            }
            if (scan.routineBytes > 0L && scan.resumableBytes <= 0L) {
                val sizeLabel = formatCacheSize(scan.routineBytes)
                trackDialog(
                    AlertDialog.Builder(this@SettingsActivity)
                        .setTitle(R.string.settings_clear_cache)
                        .setMessage(getString(R.string.settings_clear_cache_confirm_msg, sizeLabel))
                        .setPositiveButton(R.string.ok) { _, _ ->
                            performClearCache(includeResumable = false, expectedBytes = scan.routineBytes)
                        }
                        .setNegativeButton(R.string.cancel, null)
                        .show()
                )
            } else if (scan.routineBytes > 0L && scan.resumableBytes > 0L) {
                val routineLabel = formatCacheSize(scan.routineBytes)
                val resumableLabel = formatCacheSize(scan.resumableBytes)
                val msg = GamepadBridge.tr(
                    this@SettingsActivity,
                    "${getString(R.string.settings_clear_cache_confirm_msg, routineLabel)}\n\n已自动保留暂停的断点续传下载数据（$resumableLabel）。",
                    "${getString(R.string.settings_clear_cache_confirm_msg, routineLabel)}\n\n一時停止中のダウンロードデータ（$resumableLabel）は保持されます。",
                    "${getString(R.string.settings_clear_cache_confirm_msg, routineLabel)}\n\nPaused download progress ($resumableLabel) will be preserved."
                )
                val clearAllLabel = GamepadBridge.tr(
                    this@SettingsActivity,
                    "连同续传数据一起清除",
                    "再開データも削除",
                    "Also Clear Paused Data"
                )
                trackDialog(
                    AlertDialog.Builder(this@SettingsActivity)
                        .setTitle(R.string.settings_clear_cache)
                        .setMessage(msg)
                        .setPositiveButton(R.string.ok) { _, _ ->
                            performClearCache(includeResumable = false, expectedBytes = scan.routineBytes)
                        }
                        .setNeutralButton(clearAllLabel) { _, _ ->
                            confirmDiscardResumableDownloads(
                                includeRoutine = true,
                                resumableBytes = scan.resumableBytes,
                                expectedTotalBytes = scan.totalBytes
                            )
                        }
                        .setNegativeButton(R.string.cancel, null)
                        .show()
                )
            } else {
                confirmDiscardResumableDownloads(
                    includeRoutine = false,
                    resumableBytes = scan.resumableBytes,
                    expectedTotalBytes = scan.resumableBytes
                )
            }
        }
    }

    private fun confirmDiscardResumableDownloads(
        includeRoutine: Boolean,
        resumableBytes: Long,
        expectedTotalBytes: Long
    ) {
        if (isFinishing || isDestroyed) return
        val resumableLabel = formatCacheSize(resumableBytes)
        val warnMsg = GamepadBridge.tr(
            this,
            "检测到 $resumableLabel 未完成的断点续传下载缓存。清除后下载进度将全部丢失，需要从头重新下载。确定要删除吗？",
            "一時停止中のダウンロードデータ（$resumableLabel）があります。削除すると進捗が失われ、最初から再ダウンロードが必要になります。削除しますか？",
            "Found $resumableLabel of paused download data. Deleting it will discard your download progress and require starting over. Delete anyway?"
        )
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.settings_clear_cache)
                .setMessage(warnMsg)
                .setPositiveButton(R.string.ok) { _, _ ->
                    performClearCache(includeResumable = true, expectedBytes = expectedTotalBytes, includeRoutine = includeRoutine)
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun performClearCache(
        includeResumable: Boolean,
        expectedBytes: Long,
        includeRoutine: Boolean = true
    ) {
        if (clearingCache) return
        val gameList = LauncherActivity.obtainGameList(this, refresh = false)
        if (gameList.installState is InstallState.Installing || gameList.isRestoringMod || UncensoredPatchManager.isAnyDownloading() || AppUpdater.isDownloadActive()) {
            Toast.makeText(this, R.string.settings_clear_cache_busy_toast, Toast.LENGTH_SHORT).show()
            return
        }
        clearingCache = true
        val appCtx = applicationContext
        scope.launch {
            val (beforeTotal, afterTotal) = try {
                withContext(Dispatchers.IO) {
                    val before = scanCacheTargets(appCtx)
                    val toDelete = ArrayList<File>()
                    if (includeRoutine) {
                        toDelete.addAll(before.routineTargets)
                    }
                    if (includeResumable) {
                        toDelete.addAll(before.resumableTargets)
                    }
                    deleteCacheTargetList(toDelete)
                    val after = scanCacheTargets(appCtx)
                    before.totalBytes to after.totalBytes
                }
            } finally {
                clearingCache = false
            }
            if (isFinishing || isDestroyed) return@launch
            findViewById<TextView>(R.id.value_settings_clear_cache)?.text = formatCacheSize(afterTotal)
            val freed = (beforeTotal - afterTotal).coerceAtLeast(0L)
            val freedLabel = formatCacheSize(if (freed > 0L) freed else expectedBytes)
            Toast.makeText(
                this@SettingsActivity,
                getString(R.string.settings_clear_cache_done_toast, freedLabel),
                Toast.LENGTH_SHORT
            ).show()
        }
    }

    private fun formatCacheSize(bytes: Long): String {
        if (bytes <= 0L) return "0 B"
        return OnlineInstaller.formatSize(bytes).ifEmpty { "0 B" }
    }

    private fun collectCacheRootChildren(
        cacheRoot: File?,
        nowMs: Long,
        routineOut: LinkedHashMap<File, Long>,
        resumableOut: LinkedHashMap<File, Long>
    ) {
        val children = cacheRoot?.listFiles() ?: return
        for (child in children) {
            if (child.isDirectory && child.name == "shared_reports") {
                val reports = child.listFiles().orEmpty()
                for (rep in reports) {
                    val modified = rep.lastModified()
                    if (modified <= 0L || nowMs - modified >= RECENT_SHARED_REPORT_PROTECT_MS) {
                        if (!routineOut.containsKey(rep)) {
                            routineOut[rep] = computeFileTreeBytes(rep)
                        }
                    }
                }
            } else if (child.isDirectory && child.name == UncensoredPatchManager.CACHE_DIR_NAME) {
                if (!resumableOut.containsKey(child) && !routineOut.containsKey(child)) {
                    val bytes = computeFileTreeBytes(child)
                    if (bytes > 0L) {
                        resumableOut[child] = bytes
                    } else {
                        routineOut[child] = 0L
                    }
                }
            } else {
                if (!routineOut.containsKey(child)) {
                    routineOut[child] = computeFileTreeBytes(child)
                }
            }
        }
    }

    private fun scanCacheTargets(context: Context): CacheScanResult {
        val nowMs = System.currentTimeMillis()
        val routine = LinkedHashMap<File, Long>()
        val resumable = LinkedHashMap<File, Long>()

        collectCacheRootChildren(context.cacheDir, nowMs, routine, resumable)
        context.externalCacheDirs?.filterNotNull()?.forEach { dir ->
            collectCacheRootChildren(dir, nowMs, routine, resumable)
        }
        context.filesDir.listFiles()?.filter { f ->
            f.name.startsWith(SAVE_IMPORT_TMP_PREFIX) &&
                (f.lastModified() <= 0L || nowMs - f.lastModified() >= 600_000L)
        }?.forEach { f ->
            if (!routine.containsKey(f)) {
                routine[f] = computeFileTreeBytes(f)
            }
        }

        for (root in AppStorage.gameRoots(context)) {
            val children = root.listFiles() ?: continue
            for (f in children) {
                val n = f.name
                val isResumableDir = n.startsWith(".online_base_staging_") ||
                    n == ".online_mod_cache" ||
                    n == UncensoredPatchManager.CACHE_DIR_NAME
                if (isResumableDir) {
                    if (!resumable.containsKey(f) && !routine.containsKey(f)) {
                        val bytes = computeFileTreeBytes(f)
                        if (bytes > 0L) {
                            resumable[f] = bytes
                        } else {
                            routine[f] = 0L
                        }
                    }
                    continue
                }
                val isRoutineTemp = n.startsWith(".mod_online_extract_temp") ||
                    n.startsWith(".install_temp") ||
                    n.startsWith(".mod_install_temp") ||
                    n.startsWith(".trash_") ||
                    n.startsWith(".import-") ||
                    n.startsWith(".mod-import-") ||
                    (f.isFile && n.startsWith(".archive_src_") && n.endsWith(".tmp"))
                if (isRoutineTemp && !routine.containsKey(f)) {
                    routine[f] = computeFileTreeBytes(f)
                }
            }
        }

        var routineSum = 0L
        for (bytes in routine.values) {
            routineSum += bytes
        }
        var resumableSum = 0L
        for (bytes in resumable.values) {
            resumableSum += bytes
        }
        return CacheScanResult(
            routineTargets = routine.keys.toList(),
            routineBytes = routineSum,
            resumableTargets = resumable.keys.toList(),
            resumableBytes = resumableSum
        )
    }

    private fun computeFileTreeBytes(file: File): Long {
        if (!file.exists()) return 0L
        if (file.isFile) return file.length().coerceAtLeast(0L)
        var sum = 0L
        val children = file.listFiles() ?: return 0L
        for (child in children) {
            sum += computeFileTreeBytes(child)
        }
        return sum
    }

    private fun deleteCacheTargetList(targets: List<File>) {
        for (target in targets) {
            try {
                if (target.isDirectory) {
                    target.deleteRecursively()
                } else {
                    target.delete()
                }
            } catch (_: Throwable) {
            }
        }
    }

    private fun gameSortSummaryLabel(mode: GameSortMode): String = getString(when (mode) {
        GameSortMode.CATALOG -> R.string.game_sort_catalog_short
        GameSortMode.NAME -> R.string.game_sort_name_short
        GameSortMode.RATING -> R.string.game_sort_rating_short
        GameSortMode.RELEASE_DATE -> R.string.game_sort_release_date_short
    })

    private fun gameSortLabel(mode: GameSortMode): String = getString(when (mode) {
        GameSortMode.CATALOG -> R.string.game_sort_catalog
        GameSortMode.NAME -> R.string.game_sort_name
        GameSortMode.RATING -> R.string.game_sort_rating
        GameSortMode.RELEASE_DATE -> R.string.game_sort_release_date
    })

    private fun showGameSortDialog() {
        val modes = GameSortMode.values()
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.settings_game_sort)
                .setSingleChoiceItems(modes.map { gameSortLabel(it) }.toTypedArray(),
                    modes.indexOf(AppSettings.getGameSortMode(this))) { dlg, which ->
                    AppSettings.setGameSortMode(this, modes[which])
                    dlg.dismiss()
                    refreshSettingsUi()
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun defaultHomeFilterLabel(filter: LauncherHomeFilter): String = getString(when (filter) {
        LauncherHomeFilter.ALL -> R.string.launcher_filter_all
        LauncherHomeFilter.FAVORITES -> R.string.launcher_filter_favorites
        LauncherHomeFilter.INSTALLED -> R.string.launcher_filter_installed
        LauncherHomeFilter.SYSTEM4 -> R.string.launcher_filter_system4
        LauncherHomeFilter.SYSTEM35 -> R.string.launcher_filter_system35
        LauncherHomeFilter.SYSTEM13 -> R.string.launcher_filter_system13
    })

    private fun showDefaultHomeDialog() {
        val filters = LauncherHomeFilter.values()
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.settings_default_home)
                .setSingleChoiceItems(
                    filters.map { defaultHomeFilterLabel(it) }.toTypedArray(),
                    filters.indexOf(AppSettings.getDefaultHomeFilter(this))
                ) { dlg, which ->
                    AppSettings.setDefaultHomeFilter(this, filters[which])
                    dlg.dismiss()
                    refreshSettingsUi()
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private data class PalettePreview(
        val primary: Int,
        val onPrimary: Int,
        val tonalBg: Int,
        val canvasBg: Int
    )

    private fun colorPaletteLabel(palette: String): String = when (palette) {
        AppSettings.PALETTE_MONET -> getString(R.string.palette_monet)
        AppSettings.PALETTE_SAKURA -> getString(R.string.palette_sakura)
        AppSettings.PALETTE_OCEAN -> getString(R.string.palette_ocean)
        AppSettings.PALETTE_FOREST -> getString(R.string.palette_forest)
        AppSettings.PALETTE_AMBER -> getString(R.string.palette_amber)
        AppSettings.PALETTE_VIOLET -> getString(R.string.palette_violet)
        AppSettings.PALETTE_CUSTOM -> "${getString(R.string.palette_custom)} ${CustomPalette.formatHex(AppSettings.getCustomPaletteColor(this))}"
        else -> getString(R.string.palette_indigo)
    }

    private fun colorPaletteShortLabel(palette: String): String = getString(when (palette) {
        AppSettings.PALETTE_MONET -> R.string.palette_monet_short
        AppSettings.PALETTE_SAKURA -> R.string.palette_sakura_short
        AppSettings.PALETTE_OCEAN -> R.string.palette_ocean_short
        AppSettings.PALETTE_FOREST -> R.string.palette_forest_short
        AppSettings.PALETTE_AMBER -> R.string.palette_amber_short
        AppSettings.PALETTE_VIOLET -> R.string.palette_violet_short
        AppSettings.PALETTE_CUSTOM -> R.string.palette_custom_short
        else -> R.string.palette_indigo_short
    })

    private fun palettePreviewColors(palette: String, state: PaletteStripState): PalettePreview = when (palette) {
        AppSettings.PALETTE_MONET -> PalettePreview(
            primary = getColor(R.color.monet_primary),
            onPrimary = getColor(R.color.monet_on_primary),
            tonalBg = getColor(R.color.monet_tone_primary_bg),
            canvasBg = getColor(R.color.monet_bg)
        )
        AppSettings.PALETTE_SAKURA -> PalettePreview(
            primary = getColor(R.color.sakura_primary),
            onPrimary = getColor(R.color.sakura_on_primary),
            tonalBg = getColor(R.color.sakura_tone_primary_bg),
            canvasBg = getColor(R.color.sakura_bg)
        )
        AppSettings.PALETTE_OCEAN -> PalettePreview(
            primary = getColor(R.color.ocean_primary),
            onPrimary = getColor(R.color.ocean_on_primary),
            tonalBg = getColor(R.color.ocean_tone_primary_bg),
            canvasBg = getColor(R.color.ocean_bg)
        )
        AppSettings.PALETTE_FOREST -> PalettePreview(
            primary = getColor(R.color.forest_primary),
            onPrimary = getColor(R.color.forest_on_primary),
            tonalBg = getColor(R.color.forest_tone_primary_bg),
            canvasBg = getColor(R.color.forest_bg)
        )
        AppSettings.PALETTE_AMBER -> PalettePreview(
            primary = getColor(R.color.amber_primary),
            onPrimary = getColor(R.color.amber_on_primary),
            tonalBg = getColor(R.color.amber_tone_primary_bg),
            canvasBg = getColor(R.color.amber_bg)
        )
        AppSettings.PALETTE_VIOLET -> PalettePreview(
            primary = getColor(R.color.violet_primary),
            onPrimary = getColor(R.color.violet_on_primary),
            tonalBg = getColor(R.color.violet_tone_primary_bg),
            canvasBg = getColor(R.color.violet_bg)
        )
        AppSettings.PALETTE_CUSTOM -> {
            val tokens = CustomPalette.derive(state.seed, state.night)
            PalettePreview(
                primary = tokens.primary,
                onPrimary = tokens.onPrimary,
                tonalBg = tokens.tonePrimaryBg,
                canvasBg = tokens.bg
            )
        }
        else -> PalettePreview(
            primary = getColor(R.color.ui_primary),
            onPrimary = getColor(R.color.ui_on_primary),
            tonalBg = getColor(R.color.tone_primary_bg),
            canvasBg = getColor(R.color.ui_bg)
        )
    }

    private data class PaletteStripState(val palette: String, val seed: Int, val night: Boolean)
    private var paletteStripState: PaletteStripState? = null

    private fun rebuildPaletteStrip(activePalette: String) {
        val strip = findViewById<LinearLayout>(R.id.settings_palette_strip) ?: return
        val state = PaletteStripState(activePalette, AppSettings.getCustomPaletteColor(this), UiKit.isNight(this))
        if (paletteStripState == state) return
        paletteStripState = state
        strip.removeAllViews()
        val swatchSize = UiKit.dpInt(this, 48)
        val itemWidth = UiKit.dpInt(this, 62)
        val itemGap = UiKit.dpInt(this, 4)
        val rippleColor = ColorStateList.valueOf(getColor(R.color.ui_ripple))
        val itemCorner = UiKit.dp(this, 14f)
        val accent = UiKit.primaryColor(this)
        val secondaryText = getColor(R.color.ui_text_secondary)

        val palettes = AppSettings.availableColorPalettes()
        palettes.forEachIndexed { idx, palette ->
            val selected = palette == activePalette
            val colors = palettePreviewColors(palette, state)
            val fullName = colorPaletteLabel(palette)
            val shortName = colorPaletteShortLabel(palette)

            val tile = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                gravity = Gravity.CENTER_HORIZONTAL
                isClickable = true
                isFocusable = true
                isSelected = selected
                tag = palette
                contentDescription = fullName
                setPadding(UiKit.dpInt(this@SettingsActivity, 4), UiKit.dpInt(this@SettingsActivity, 6), UiKit.dpInt(this@SettingsActivity, 4), UiKit.dpInt(this@SettingsActivity, 6))
                val mask = GradientDrawable().apply {
                    cornerRadius = itemCorner
                    setColor(Color.WHITE)
                }
                background = RippleDrawable(rippleColor, null, mask)
                setOnClickListener { clickedView ->
                    if (palette == AppSettings.PALETTE_CUSTOM) {
                        showCustomPaletteDialog(clickedView)
                    } else if (palette != AppSettings.getColorPalette(this@SettingsActivity)) {
                        recreateWithThemeTransition(clickedView, circularReveal = true) {
                            AppSettings.setColorPalette(this@SettingsActivity, palette)
                        }
                    }
                }
            }

            val disc = ImageView(this).apply {
                importantForAccessibility = View.IMPORTANT_FOR_ACCESSIBILITY_NO
                setImageDrawable(
                    UiKit.paletteSwatchDrawable(
                        context = this@SettingsActivity,
                        primary = colors.primary,
                        onPrimary = colors.onPrimary,
                        tonalBg = colors.tonalBg,
                        canvasBg = colors.canvasBg,
                        selected = selected
                    )
                )
            }
            tile.addView(disc, LinearLayout.LayoutParams(swatchSize, swatchSize))

            val label = TextView(this).apply {
                text = shortName
                textSize = 11.5f
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
                gravity = Gravity.CENTER
                importantForAccessibility = View.IMPORTANT_FOR_ACCESSIBILITY_NO
                setTypeface(null, if (selected) Typeface.BOLD else Typeface.NORMAL)
                setTextColor(if (selected) accent else secondaryText)
            }
            tile.addView(
                label,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply { topMargin = UiKit.dpInt(this@SettingsActivity, 5) }
            )

            strip.addView(
                tile,
                LinearLayout.LayoutParams(itemWidth, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                    if (idx < palettes.lastIndex) marginEnd = itemGap
                }
            )
        }
    }

    private fun showCustomPaletteDialog(anchorView: View? = null) {
        val initialSeed = if (AppSettings.getColorPalette(this) == AppSettings.PALETTE_CUSTOM) {
            AppSettings.getCustomPaletteColor(this)
        } else {
            UiKit.primaryColor(this)
        }
        trackDialog(
            CustomPaletteDialog.show(this, initialSeed) { pickedColor ->
                val currentPalette = AppSettings.getColorPalette(this)
                val currentSeed = AppSettings.getCustomPaletteColor(this)
                if (currentPalette != AppSettings.PALETTE_CUSTOM || pickedColor != currentSeed) {
                    val anchor = anchorView ?: findViewById(R.id.row_settings_palette)
                    recreateWithThemeTransition(anchor, circularReveal = true) {
                        AppSettings.setCustomPaletteColor(this, pickedColor)
                        AppSettings.setColorPalette(this, AppSettings.PALETTE_CUSTOM)
                    }
                }
            },
            applyCustomTheme = false
        )
    }

    private fun recreateWithThemeTransition(
        anchorView: View?,
        circularReveal: Boolean,
        beforeRecreate: (() -> Unit)? = null,
    ) {
        ThemeTransition.recreateAnimated(
            activity = this,
            anchorView = anchorView,
            circularReveal = circularReveal,
            beforeRecreate = beforeRecreate,
        )
    }

    private fun showThemeDialog() {
        val modes = intArrayOf(
            AppSettings.THEME_AUTO,
            AppSettings.THEME_LIGHT,
            AppSettings.THEME_DARK
        )
        val labels = arrayOf(
            getString(R.string.theme_auto),
            getString(R.string.theme_light),
            getString(R.string.theme_dark)
        )
        val currentMode = AppSettings.getThemeMode(this)
        val checkedIdx = modes.indexOf(currentMode).coerceAtLeast(0)

        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.settings_theme)
                .setSingleChoiceItems(labels, checkedIdx) { dlg, which ->
                    val nextMode = modes.getOrElse(which) { AppSettings.THEME_AUTO }
                    dlg.dismiss()
                    if (nextMode != currentMode) {
                        val prevEffectiveBits = AppSettings.effectiveNightBits(currentMode)
                        val nextEffectiveBits = AppSettings.effectiveNightBits(nextMode)
                        if (prevEffectiveBits != nextEffectiveBits ||
                            nextEffectiveBits == Configuration.UI_MODE_NIGHT_UNDEFINED
                        ) {
                            recreateWithThemeTransition(findViewById(R.id.row_settings_theme), circularReveal = true) {
                                AppSettings.setThemeMode(this, nextMode)
                            }
                        } else {
                            AppSettings.setThemeMode(this, nextMode)
                            syncAppliedThemeMode(nextMode)
                            refreshSettingsUi()
                        }
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun showLanguageDialog() {
        val codes = arrayOf(
            AppSettings.LANG_AUTO,
            AppSettings.LANG_ZH,
            AppSettings.LANG_JA,
            AppSettings.LANG_EN
        )
        val labels = arrayOf(
            getString(R.string.lang_auto),
            getString(R.string.lang_zh),
            getString(R.string.lang_ja),
            getString(R.string.lang_en)
        )
        val currentLang = AppSettings.getLanguageMode(this)
        val checkedIdx = codes.indexOf(currentLang).coerceAtLeast(0)

        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.settings_language)
                .setSingleChoiceItems(labels, checkedIdx) { dlg, which ->
                    val nextLang = codes.getOrElse(which) { AppSettings.LANG_AUTO }
                    dlg.dismiss()
                    if (nextLang != currentLang) {
                        recreateWithThemeTransition(anchorView = null, circularReveal = false) {
                            AppSettings.setLanguageMode(this, nextLang)
                        }
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun downloadConcurrencyLabel(count: Int): String =
        getString(R.string.download_concurrency_value, AppSettings.normalizeDownloadConcurrency(count))

    private fun showDownloadConcurrencyDialog() {
        val minVal = AppSettings.MIN_DOWNLOAD_CONCURRENCY
        val maxVal = AppSettings.MAX_DOWNLOAD_CONCURRENCY
        var selected = AppSettings.getDownloadConcurrency(this)
        val density = resources.displayMetrics.density
        val padH = (24 * density).toInt()
        val padV = (14 * density).toInt()

        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(padH, padV, padH, padV / 2)
        }
        val valueView = TextView(this).apply {
            text = downloadConcurrencyLabel(selected)
            textSize = 20f
            setTypeface(null, Typeface.BOLD)
            gravity = Gravity.CENTER_HORIZONTAL
            setTextColor(getColor(R.color.ui_text_primary))
        }
        val seekBar = SeekBar(this).apply {
            max = maxVal - minVal
            progress = selected - minVal
            UiKit.tintSeekBar(this, UiKit.primaryColor(this@SettingsActivity))
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, progress: Int, fromUser: Boolean) {
                    selected = AppSettings.normalizeDownloadConcurrency(minVal + progress)
                    valueView.text = downloadConcurrencyLabel(selected)
                }

                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        val ticksRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, (2 * density).toInt(), 0, (10 * density).toInt())
        }
        val tickColor = getColor(R.color.ui_text_tertiary)
        ticksRow.addView(TextView(this).apply {
            text = minVal.toString()
            textSize = 12f
            setTextColor(tickColor)
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        })
        ticksRow.addView(TextView(this).apply {
            text = AppSettings.DEFAULT_DOWNLOAD_CONCURRENCY.toString()
            textSize = 12f
            gravity = Gravity.CENTER_HORIZONTAL
            setTextColor(tickColor)
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        })
        ticksRow.addView(TextView(this).apply {
            text = maxVal.toString()
            textSize = 12f
            gravity = Gravity.END
            setTextColor(tickColor)
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        })
        val summaryView = TextView(this).apply {
            text = getString(R.string.download_concurrency_summary)
            textSize = 13f
            setTextColor(getColor(R.color.ui_text_secondary))
        }
        container.addView(valueView, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = (10 * density).toInt() })
        container.addView(seekBar, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
        ))
        container.addView(ticksRow, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
        ))
        container.addView(summaryView, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
        ))

        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.settings_download_concurrency)
                .setView(container)
                .setPositiveButton(R.string.ok) { _, _ ->
                    AppSettings.setDownloadConcurrency(this, selected)
                    refreshSettingsUi()
                }
                .setNeutralButton(R.string.download_concurrency_reset) { _, _ ->
                    AppSettings.setDownloadConcurrency(this, AppSettings.DEFAULT_DOWNLOAD_CONCURRENCY)
                    refreshSettingsUi()
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun onOnlineInstallClicked() {
        val currentlyEnabled = AppSettings.isOnlineInstallEnabled(this)
        if (currentlyEnabled) {
            AppSettings.setOnlineInstallEnabled(this, false)
            refreshSettingsUi()
            return
        }

        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.online_disclaimer_title)
                .setMessage(buildOnlineDisclaimerText())
                .setPositiveButton(R.string.online_disclaimer_agree) { _, _ ->
                    AppSettings.setOnlineInstallEnabled(this, true)
                    refreshSettingsUi()
                }
                .setNegativeButton(R.string.cancel) { _, _ ->
                    refreshSettingsUi()
                }
                .setOnCancelListener {
                    refreshSettingsUi()
                }
                .show()
                .applyOnlineDisclaimerTypography()
        )
    }
}

internal fun Context.buildOnlineDisclaimerText(): CharSequence {
    val raw = getString(R.string.online_disclaimer_msg)
    val lines = raw.split('\n')
    val sb = SpannableStringBuilder()
    val headingColor = getColor(R.color.ui_text_primary)
    for ((index, line) in lines.withIndex()) {
        if (index > 0) sb.append('\n')
        val start = sb.length
        sb.append(line)
        val end = sb.length
        if (line.startsWith("第") || line.startsWith("Article ")) {
            sb.setSpan(StyleSpan(Typeface.BOLD), start, end, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE)
            sb.setSpan(ForegroundColorSpan(headingColor), start, end, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE)
        }
    }
    return sb
}

internal fun AlertDialog.applyOnlineDisclaimerTypography(): AlertDialog = apply {
    findViewById<TextView>(android.R.id.message)?.apply {
        textSize = 13.5f
        setLineSpacing(0f, 1.28f)
    }
}
