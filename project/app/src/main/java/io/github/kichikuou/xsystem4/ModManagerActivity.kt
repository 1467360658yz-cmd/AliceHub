package io.github.kichikuou.xsystem4

import android.annotation.SuppressLint
import android.app.AlertDialog
import android.app.Dialog
import android.content.Intent
import android.os.Bundle
import android.view.LayoutInflater
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.BaseAdapter
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.ProgressBar
import android.widget.TextView
import android.widget.Toast
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

private const val REQ_MOD_LOCAL_ARCHIVE = 204
private const val REQ_MOD_LOCAL_DIR = 205

// Status-card views live in mod_manager_header, added with addHeaderView. Lint only
// sees the activity layout, so those ids look missing.
@SuppressLint("MissingInflatedId")
class ModManagerActivity : ThemedActivity(), GameListObserver, GameAccentHost {
    companion object {
        const val EXTRA_GAME_PATH = "EXTRA_GAME_PATH"
        const val EXTRA_GAME_ID = "EXTRA_GAME_ID"
        private const val STATE_TARGET_PATH = "STATE_MOD_MGR_TARGET_PATH"
        private const val STATE_TARGET_GAME_ID = "STATE_MOD_MGR_TARGET_GAME_ID"
        private const val STATE_SELECTED_GROUP = "STATE_MOD_MGR_SELECTED_GROUP"
        private const val STATE_USER_PICKED_GROUP = "STATE_MOD_MGR_USER_PICKED_GROUP"
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var catalogJob: Job? = null
    private var catalogLoadGen: Long = 0L
    private var progressDialog: Dialog? = null
    private var restoreProgressDialog: Dialog? = null
    private val trackedDialogs = mutableListOf<Dialog>()
    private var lastProgressRenderMs: Long = 0L

    private lateinit var gameList: GameList
    private var targetGameId: String = GameCatalog.ID_RANCE10
    private lateinit var descriptor: GameDescriptor
    private val isCnPatch: Boolean
        get() = descriptor.isCnPatch
    private var currentTargetPath: String = ""
    private var currentTarget: Item? = null
    private lateinit var adapter: ModReleaseAdapter

    private var releases: List<ModReleaseEntry> = emptyList()
    private var selectedGroup: String = ""
    private var userPickedGroup: Boolean = false
    private var renderedGroupKey: String? = null
    private var appliedAccentColor: Int? = null
    private var isLoadingCatalog: Boolean = false
    private var catalogLoadError: Boolean = false

    private var pendingPostResumeAction: (() -> Unit)? = null

    override fun activeGameAccentColor(): Int? =
        if (::descriptor.isInitialized) descriptor.accentColor else null

    private fun <T : Dialog> trackDialog(dlg: T): T {
        HighRefreshRate.apply(dlg)
        if (dlg is AlertDialog && ::descriptor.isInitialized) {
            UiKit.tintAlertDialog(dlg, descriptor.accentColor)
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

    private fun safeDismiss(dlg: Dialog?) {
        if (dlg != null && !isDestroyed && dlg.isShowing) {
            try {
                dlg.dismiss()
            } catch (_: Throwable) {
            }
        }
    }

    private fun isOnlineModCatalogEnabled(): Boolean =
        ::descriptor.isInitialized &&
            descriptor.supportsOnlineMod &&
            descriptor.effectiveOverlayCdnUrl != null &&
            AppSettings.isOnlineInstallEnabled(this)

    private fun isInstallingCurrentTarget(): Boolean {
        if (!::gameList.isInitialized) return false
        val target = currentTarget
        return gameList.isInstallingForGame(targetGameId) ||
            (target != null && gameList.isInstallingInto(target))
    }

    private fun resolveGameContext(srcIntent: Intent?, savedInstanceState: Bundle? = null) {
        val pathExtra = savedInstanceState?.getString(STATE_TARGET_PATH)?.takeIf { it.isNotBlank() }
            ?: srcIntent?.getStringExtra(EXTRA_GAME_PATH)?.takeIf { it.isNotBlank() }
        val idExtra = savedInstanceState?.getString(STATE_TARGET_GAME_ID)?.takeIf { it.isNotBlank() }
            ?: srcIntent?.getStringExtra(EXTRA_GAME_ID)?.takeIf { it.isNotBlank() }
        if (savedInstanceState != null || srcIntent != null) {
            currentTargetPath = pathExtra?.let { AppStorage.resolveGamePath(this, it) } ?: ""
            currentTarget = null
        }
        targetGameId = idExtra ?: if (currentTargetPath.isNotBlank()) {
            val f = File(currentTargetPath)
            GameCatalog.classifyDirectory(f, f.name)
        } else {
            GameCatalog.ID_RANCE10
        }
        descriptor = GameCatalog.descriptorFor(this, targetGameId, gameList)
        title = getString(if (isCnPatch) R.string.action_install_cn_patch else R.string.mod_mgr_activity_title)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_mod_manager)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        // The status card and its buttons scroll with the list as its header. It has to be
        // added before the adapter is set; its views are then found by findViewById() as usual.
        val listView = findViewById<ListView>(R.id.mod_mgr_version_list)
        listView.addHeaderView(
            layoutInflater.inflate(R.layout.mod_manager_header, listView, false), null, false
        )

        gameList = LauncherActivity.obtainGameList(this)
        resolveGameContext(intent, savedInstanceState)
        selectedGroup = savedInstanceState?.getString(STATE_SELECTED_GROUP).orEmpty()
        userPickedGroup = savedInstanceState?.getBoolean(STATE_USER_PICKED_GROUP, false) ?: false
        val candidates = overlayGameItems()
        if (candidates.isEmpty()) {
            Toast.makeText(this, R.string.mod_no_game_installed, Toast.LENGTH_SHORT).show()
            finish()
            return
        }

        if (currentTargetPath.isBlank()) {
            currentTargetPath = candidates[0].path.path
        }
        rebindCurrentTarget()

        adapter = ModReleaseAdapter()
        listView.adapter = adapter
        applyThemeAccent(descriptor.accentColor)

        findViewById<View>(R.id.btn_mod_mgr_switch_game).setOnClickListener {
            showSwitchGameDialog()
        }
        findViewById<View>(R.id.btn_mod_mgr_update).setOnClickListener {
            onPrimaryUpdateClicked()
        }
        findViewById<View>(R.id.btn_mod_mgr_local).setOnClickListener {
            showLocalModInstallDialog()
        }
        findViewById<View>(R.id.btn_mod_mgr_restore).setOnClickListener {
            confirmRestoreVanilla()
        }
        findViewById<View>(R.id.mod_mgr_uid_card).setOnClickListener {
            openRance10UidManager()
        }
        findViewById<View>(R.id.btn_mod_mgr_uid_open).setOnClickListener {
            openRance10UidManager()
        }

        listView.setOnItemClickListener { _, _, pos, _ ->
            val index = pos - listView.headerViewsCount
            if (index in visibleReleases().indices) {
                showReleaseDetailDialog(index)
            }
        }

        handleRestoreDialogIntent(intent)
        if (isOnlineModCatalogEnabled()) {
            loadCatalog()
        } else {
            updateUi()
        }
    }

    override fun onPostCreate(savedInstanceState: Bundle?) {
        super.onPostCreate(savedInstanceState)
        if (::descriptor.isInitialized) {
            appliedAccentColor = null
            applyThemeAccent(descriptor.accentColor)
        }
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        if (currentTargetPath.isNotBlank()) {
            outState.putString(STATE_TARGET_PATH, currentTargetPath)
        }
        if (targetGameId.isNotBlank()) {
            outState.putString(STATE_TARGET_GAME_ID, targetGameId)
        }
        if (selectedGroup.isNotBlank()) {
            outState.putString(STATE_SELECTED_GROUP, selectedGroup)
        }
        outState.putBoolean(STATE_USER_PICKED_GROUP, userPickedGroup)
    }

    override fun onNewIntent(intent: Intent?) {
        super.onNewIntent(intent)
        if (intent != null && (intent.hasExtra(EXTRA_GAME_ID) || intent.hasExtra(EXTRA_GAME_PATH))) {
            setIntent(intent)
        }
        val prevGameId = targetGameId
        resolveGameContext(intent)
        val bound = if (::gameList.isInitialized) rebindCurrentTarget() else false
        if (!bound) {
            catalogLoadGen++
            catalogJob?.cancel()
            catalogJob = null
            isLoadingCatalog = false
            catalogLoadError = false
            releases = emptyList()
            selectedGroup = ""
            userPickedGroup = false
            renderedGroupKey = null
            Toast.makeText(this, R.string.mod_no_game_installed, Toast.LENGTH_SHORT).show()
            finish()
            return
        }
        if (targetGameId != prevGameId) {
            catalogLoadGen++
            catalogJob?.cancel()
            catalogJob = null
            isLoadingCatalog = false
            releases = emptyList()
            selectedGroup = ""
            userPickedGroup = false
            renderedGroupKey = null
            catalogLoadError = false
            if (isOnlineModCatalogEnabled()) {
                loadCatalog()
            }
        }
        if (::gameList.isInitialized && gameList.size > 0) {
            handleRestoreDialogIntent(intent)
            updateUi()
            renderInstallState(gameList.installState)
        }
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == InstallForegroundService.REQ_POST_NOTIFICATIONS) {
            InstallForegroundService.flushLatestNotification(this)
        }
    }

    private fun handleRestoreDialogIntent(srcIntent: Intent?) {
        if (srcIntent?.getBooleanExtra(InstallForegroundService.EXTRA_RESTORE_INSTALL_DIALOG, false) == true) {
            srcIntent.removeExtra(InstallForegroundService.EXTRA_RESTORE_INSTALL_DIALOG)
            if (isInstallingCurrentTarget()) {
                gameList.restoreInstallProgress()
            }
        }
    }

    override fun onResume() {
        super.onResume()
        gameList = LauncherActivity.obtainGameList(this)
        if (!rebindCurrentTarget()) {
            finish()
            return
        }
        gameList.observer = this
        val onlineEnabled = isOnlineModCatalogEnabled()
        if (!onlineEnabled) {
            catalogLoadGen++
            catalogJob?.cancel()
            catalogJob = null
            isLoadingCatalog = false
            catalogLoadError = false
            releases = emptyList()
            selectedGroup = ""
            userPickedGroup = false
            renderedGroupKey = null
        } else if (releases.isEmpty() && !isLoadingCatalog && !catalogLoadError) {
            loadCatalog()
        }
        if (gameList.isRestoringMod) {
            showRestoreProgressDialog()
        } else {
            dismissRestoreProgressDialog()
        }
        updateUi()
        renderInstallState(gameList.installState)

        val postAction = pendingPostResumeAction
        pendingPostResumeAction = null
        postAction?.invoke()
    }

    override fun onPause() {
        if (::gameList.isInitialized && gameList.observer === this) {
            gameList.observer = null
        }
        dismissProgressDialog()
        dismissRestoreProgressDialog()
        super.onPause()
    }

    override fun onDestroy() {
        dismissProgressDialog()
        dismissRestoreProgressDialog()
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

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        when (requestCode) {
            REQ_MOD_LOCAL_ARCHIVE -> {
                val uri = if (resultCode == RESULT_OK) data?.data else null
                if (uri != null) {
                    pendingPostResumeAction = {
                        ensureGameNotRunning(this) {
                            InstallForegroundService.requestNotificationPermissionIfNeeded(this)
                            if (rebindCurrentTarget()) {
                                val target = currentTarget ?: return@ensureGameNotRunning
                                gameList.installModArchive(target, uri)
                                updateUi()
                                renderInstallState(gameList.installState)
                            }
                        }
                    }
                }
            }
            REQ_MOD_LOCAL_DIR -> {
                val uri = if (resultCode == RESULT_OK) data?.data else null
                if (uri != null) {
                    pendingPostResumeAction = {
                        ensureGameNotRunning(this) {
                            InstallForegroundService.requestNotificationPermissionIfNeeded(this)
                            if (rebindCurrentTarget()) {
                                val target = currentTarget ?: return@ensureGameNotRunning
                                gameList.installModDirectory(target, uri)
                                updateUi()
                                renderInstallState(gameList.installState)
                            }
                        }
                    }
                }
            }
        }
    }

    private fun overlayGameItems(): List<Item> =
        GameCatalog.matchingItems(gameList, targetGameId)

    private fun rebindCurrentTarget(): Boolean {
        val candidates = overlayGameItems()
        if (candidates.isEmpty()) {
            currentTarget = null
            currentTargetPath = ""
            return false
        }
        val resolved = if (currentTargetPath.isNotBlank()) AppStorage.resolveGamePath(this, currentTargetPath) else ""
        val bound = candidates.firstOrNull { it.path.path == resolved } ?: candidates[0]
        currentTarget = bound
        currentTargetPath = bound.path.path
        return true
    }

    private fun availableGroups(): List<String> =
        OnlineInstaller.distinctModGroups(releases)

    private fun visibleReleases(): List<ModReleaseEntry> =
        OnlineInstaller.releasesForGroup(releases, selectedGroup)

    private fun syncSelectedGroupWithInstalled(forceAuto: Boolean = false) {
        val groups = availableGroups()
        if (groups.size <= 1) {
            selectedGroup = groups.firstOrNull().orEmpty()
            return
        }
        val currentStillValid = selectedGroup.isNotBlank() &&
            groups.any { it.equals(selectedGroup, ignoreCase = true) }
        if (!forceAuto && userPickedGroup && currentStillValid) {
            return
        }
        val target = currentTarget
        val installedGroup = if (target != null && gameList.hasInstalledMod(target)) {
            val info = gameList.getInstalledModInfo(target)
            val idx = OnlineInstaller.matchInstalledIndex(releases, info)
            val fromCatalog = if (idx in releases.indices) releases[idx].group else ""
            fromCatalog.ifBlank { info?.group.orEmpty() }
        } else {
            ""
        }
        val matchedGroup = groups.firstOrNull { it.equals(installedGroup, ignoreCase = true) }
        selectedGroup = matchedGroup ?: if (currentStillValid) {
            groups.first { it.equals(selectedGroup, ignoreCase = true) }
        } else {
            groups[0]
        }
    }

    private fun loadCatalog() {
        val rawCdnBaseUrl = if (isOnlineModCatalogEnabled()) descriptor.effectiveOverlayCdnUrl else null
        if (rawCdnBaseUrl == null) {
            catalogLoadGen++
            catalogJob?.cancel()
            catalogJob = null
            isLoadingCatalog = false
            catalogLoadError = false
            releases = emptyList()
            selectedGroup = ""
            userPickedGroup = false
            renderedGroupKey = null
            updateUi()
            return
        }
        val loadGen = ++catalogLoadGen
        val loadGameId = targetGameId
        catalogJob?.cancel()
        isLoadingCatalog = true
        catalogLoadError = false
        updateUi()

        val cdnBaseUrl = AppSettings.canonicalCdnUrl(rawCdnBaseUrl)
        val catalogRelPath = descriptor.overlayCatalogRelPath
        catalogJob = scope.launch {
            try {
                val loaded = withContext(Dispatchers.IO) {
                    OnlineInstaller.fetchModCatalog(cdnBaseUrl, catalogRelPath)
                }
                if (loadGen != catalogLoadGen || loadGameId != targetGameId || isFinishing || isDestroyed) {
                    return@launch
                }
                releases = loaded
                syncLocalModVersionWithCatalog(loaded)
                syncSelectedGroupWithInstalled()
                isLoadingCatalog = false
                catalogLoadError = false
                updateUi()
            } catch (e: kotlinx.coroutines.CancellationException) {
                throw e
            } catch (_: Exception) {
                if (loadGen != catalogLoadGen || loadGameId != targetGameId || isFinishing || isDestroyed) {
                    return@launch
                }
                isLoadingCatalog = false
                catalogLoadError = true
                updateUi()
            }
        }
    }

    private fun syncLocalModVersionWithCatalog(catalog: List<ModReleaseEntry>) {
        val target = currentTarget ?: return
        if (catalog.isEmpty()) return
        val hasMod = gameList.hasInstalledMod(target)
        if (!hasMod) return
        val installed = gameList.getInstalledModInfo(target) ?: return
        val idx = OnlineInstaller.matchInstalledIndex(catalog, installed)
        if (idx !in catalog.indices) return
        val matched = catalog[idx]
        val needsGroupSync = matched.group.isNotBlank() && installed.group != matched.group
        if (installed.version != matched.version || (installed.fileId <= 0 && matched.fileId > 0) || needsGroupSync) {
            val resolvedBaseVer = if (!matched.isPatch) {
                matched.version
            } else {
                matched.baseVersion ?: installed.baseVersion
            }
            val resolvedBaseFid = if (!matched.isPatch) {
                matched.fileId
            } else {
                matched.baseFileId ?: installed.baseFileId
            }
            InstalledModInfo.write(
                target.path,
                installed.copy(
                    version = matched.version,
                    baseVersion = resolvedBaseVer,
                    fileId = if (installed.fileId > 0) installed.fileId else matched.fileId,
                    baseFileId = if (installed.baseFileId > 0) installed.baseFileId else resolvedBaseFid,
                    kind = descriptor.overlayKind,
                    group = matched.group.ifBlank { installed.group }
                )
            )
            gameList.refreshItemMetadata(target)
            rebindCurrentTarget()
        }
    }

    private fun applyThemeAccent(accent: Int) {
        if (appliedAccentColor == accent) return
        appliedAccentColor = accent
        findViewById<View>(R.id.mod_mgr_header_card)?.background =
            UiKit.accentCard(this, accent, R.dimen.ui_radius_card, clickable = false)
        findViewById<View>(R.id.mod_mgr_uid_card)?.background =
            UiKit.accentCard(this, accent, R.dimen.ui_radius_card, clickable = true)
        findViewById<Button>(R.id.btn_mod_mgr_update)?.let {
            UiKit.styleFilledAccentButton(it, accent)
        }
        for (id in intArrayOf(
            R.id.btn_mod_mgr_local,
            R.id.btn_mod_mgr_switch_game,
            R.id.btn_mod_mgr_uid_open
        )) {
            findViewById<Button>(id)?.let { UiKit.styleTonalAccentButton(it, accent) }
        }
        if (::adapter.isInitialized) {
            adapter.accentColor = accent
        }
        renderedGroupKey = null
    }

    private fun renderGroupTabs(groups: List<String>, visible: Boolean, enabled: Boolean) {
        val container = findViewById<LinearLayout>(R.id.mod_mgr_group_tabs) ?: return
        if (!visible || groups.size <= 1) {
            container.visibility = View.GONE
            if (renderedGroupKey != null) {
                container.removeAllViews()
                renderedGroupKey = null
            }
            return
        }
        container.visibility = View.VISIBLE
        val accent = descriptor.accentColor
        val renderKey = "${groups.joinToString("\u0001")}|$selectedGroup|$enabled|$accent"
        if (renderedGroupKey == renderKey && container.childCount == groups.size) {
            return
        }
        renderedGroupKey = renderKey
        container.removeAllViews()
        val gap = UiKit.dpInt(this, 8)
        for ((i, group) in groups.withIndex()) {
            val isSelected = group.equals(selectedGroup, ignoreCase = true)
            val styleRes = if (isSelected) {
                R.style.Widget_Launcher_Button_Filled
            } else {
                R.style.Widget_Launcher_Button
            }
            val btn = Button(this, null, 0, styleRes).apply {
                text = group
                isEnabled = enabled
                if (isSelected) {
                    UiKit.styleFilledAccentButton(this, accent)
                } else {
                    UiKit.styleTonalAccentButton(this, accent)
                }
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f).apply {
                    if (i > 0) marginStart = gap
                }
                setOnClickListener {
                    if (!selectedGroup.equals(group, ignoreCase = true)) {
                        selectedGroup = group
                        userPickedGroup = true
                        updateUi()
                    }
                }
            }
            container.addView(btn)
        }
    }

    private fun updateUi() {
        val target = currentTarget ?: return
        applyThemeAccent(descriptor.accentColor)
        val onlineEnabled = isOnlineModCatalogEnabled()
        val hasMod = gameList.hasInstalledMod(target)
        val installed = gameList.getInstalledModInfo(target)
        val groups = availableGroups()
        if (groups.size > 1 && (selectedGroup.isBlank() || groups.none { it.equals(selectedGroup, ignoreCase = true) })) {
            syncSelectedGroupWithInstalled()
        }
        val visible = visibleReleases()
        val installedAllIdx = if (hasMod) OnlineInstaller.matchInstalledIndex(releases, installed) else -1
        val displayVer = when {
            installedAllIdx in releases.indices -> releases[installedAllIdx].version
            installed != null && installed.version.isNotBlank() -> installed.version
            else -> ""
        }
        val installedGroup = when {
            installedAllIdx in releases.indices && releases[installedAllIdx].group.isNotBlank() ->
                releases[installedAllIdx].group
            !installed?.group.isNullOrBlank() -> installed!!.group
            else -> ""
        }
        val installedDisplayLabel = when {
            !isCnPatch && installedGroup.isNotBlank() && displayVer.isNotBlank() &&
                !installedGroup.equals(displayVer, ignoreCase = true) ->
                "$installedGroup · $displayVer"
            displayVer.isNotBlank() -> displayVer
            else -> ""
        }

        findViewById<TextView>(R.id.mod_mgr_title).text =
            getString(R.string.save_manager_current_dir, target.path.name)

        val canRestore = gameList.canRestoreVanilla(target)
        val switchingSeries = hasMod && visible.isNotEmpty() &&
            OnlineInstaller.groupsConflict(visible[0].group, installed?.group)
        val switchBlockedByNoBackup = switchingSeries && !canRestore

        val statusPart = when {
            !hasMod -> getString(if (isCnPatch) R.string.cn_patch_mgr_status_none else R.string.mod_mgr_status_none)
            installedDisplayLabel.isNotBlank() -> getString(R.string.mod_mgr_status_ver, installedDisplayLabel)
            else -> getString(if (isCnPatch) R.string.cn_patch_mgr_status_installed else R.string.mod_mgr_status_installed)
        }
        val summaryView = findViewById<TextView>(R.id.mod_mgr_summary)
        val baseSummary = if (onlineEnabled && visible.isNotEmpty()) {
            val latestPart = getString(R.string.mod_mgr_summary_format, visible[0].version)
            if (groups.size > 1 && visible[0].group.isNotBlank()) {
                "$statusPart · ${visible[0].group} $latestPart"
            } else {
                "$statusPart · $latestPart"
            }
        } else {
            statusPart
        }
        summaryView.text = if (onlineEnabled && switchBlockedByNoBackup) {
            "$baseSummary\n${getString(R.string.mod_mgr_switch_requires_vanilla)}"
        } else {
            baseSummary
        }
        summaryView.visibility = View.VISIBLE

        val isInstallingAny = gameList.installState is InstallState.Installing
        val isInstallingThis = isInstallingCurrentTarget()
        val isRestoring = gameList.isRestoringMod
        val isBusy = isInstallingAny || isRestoring
        val btnLocal = findViewById<Button>(R.id.btn_mod_mgr_local)
        findViewById<Button>(R.id.btn_mod_mgr_switch_game).isEnabled = !isBusy
        btnLocal.isEnabled = !isBusy
        val btnRestore = findViewById<Button>(R.id.btn_mod_mgr_restore)
        val restoreLabel = getString(if (isCnPatch) R.string.action_uninstall_cn_patch else R.string.action_uninstall_mod)
        if (btnRestore.text.toString() != restoreLabel) {
            btnRestore.text = restoreLabel
            btnRestore.requestLayout()
        }
        btnRestore.isEnabled = canRestore && !isBusy

        updateUidCard(target, isBusy)

        renderGroupTabs(groups, visible = onlineEnabled && groups.size > 1, enabled = !isBusy)

        val btnUpdate = findViewById<Button>(R.id.btn_mod_mgr_update)
        val prevUpdateText = btnUpdate.text?.toString()
        val showUpdateBtn = onlineEnabled || isInstallingThis
        btnUpdate.visibility = if (showUpdateBtn) View.VISIBLE else View.GONE
        val targetStartMargin = if (showUpdateBtn) UiKit.dpInt(this, 4) else 0
        (btnLocal.layoutParams as? ViewGroup.MarginLayoutParams)?.let { lp ->
            if (lp.marginStart != targetStartMargin) {
                lp.marginStart = targetStartMargin
                btnLocal.layoutParams = lp
            }
        }

        when {
            isInstallingThis -> {
                btnUpdate.text = getString(R.string.mod_mgr_btn_downloading)
                btnUpdate.isEnabled = true
            }
            isBusy -> {
                btnUpdate.text = getString(
                    when {
                        !hasMod -> R.string.mod_mgr_btn_install_latest
                        switchBlockedByNoBackup -> R.string.mod_mgr_btn_switch_needs_vanilla
                        switchingSeries -> R.string.mod_mgr_btn_switch_series
                        else -> R.string.mod_mgr_btn_update_latest
                    }
                )
                btnUpdate.isEnabled = false
            }
            !onlineEnabled -> {
                btnUpdate.isEnabled = false
            }
            isLoadingCatalog && releases.isEmpty() -> {
                btnUpdate.text = getString(R.string.mod_mgr_btn_checking)
                btnUpdate.isEnabled = false
            }
            catalogLoadError && releases.isEmpty() -> {
                btnUpdate.text = getString(R.string.mod_mgr_btn_retry)
                btnUpdate.isEnabled = true
            }
            switchBlockedByNoBackup -> {
                btnUpdate.text = getString(R.string.mod_mgr_btn_switch_needs_vanilla)
                btnUpdate.isEnabled = false
            }
            visible.isNotEmpty() -> {
                val plan = OnlineInstaller.computeUpdatePlan(visible, hasMod, installed, canRestore = canRestore)
                if (plan == null) {
                    btnUpdate.text = getString(R.string.mod_mgr_btn_up_to_date)
                    btnUpdate.isEnabled = false
                } else {
                    val baseLabel = getString(
                        when {
                            !hasMod -> R.string.mod_mgr_btn_install_latest
                            switchingSeries -> R.string.mod_mgr_btn_switch_series
                            else -> R.string.mod_mgr_btn_update_latest
                        }
                    )
                    val planBytes = plan.steps.sumOf { it.expectedSize.coerceAtLeast(0L) }
                    val sizeStr = OnlineInstaller.formatSize(planBytes)
                    btnUpdate.text = if (sizeStr.isNotEmpty()) "$baseLabel · $sizeStr" else baseLabel
                    btnUpdate.isEnabled = true
                }
            }
            else -> {
                btnUpdate.text = getString(R.string.mod_mgr_btn_install_latest)
                btnUpdate.isEnabled = false
            }
        }
        if (btnUpdate.text?.toString() != prevUpdateText) {
            btnUpdate.requestLayout()
        }

        val emptyView = findViewById<TextView>(R.id.mod_mgr_empty_view)
        if (!descriptor.supportsOnlineMod) {
            emptyView.visibility = View.GONE
        } else if (visible.isEmpty()) {
            emptyView.visibility = View.VISIBLE
            val label = when {
                !onlineEnabled -> getString(R.string.mod_mgr_online_disabled)
                isLoadingCatalog -> getString(R.string.mod_mgr_loading)
                catalogLoadError -> getString(R.string.mod_mgr_load_failed)
                else -> getString(if (isCnPatch) R.string.cn_patch_mgr_empty else R.string.mod_mgr_empty)
            }
            UiKit.bindEmptyState(
                emptyView,
                if (isCnPatch) R.drawable.ic_language else R.drawable.ic_extension,
                label
            )
        } else {
            emptyView.visibility = View.GONE
        }

        adapter.rebuild(visible)
    }

    private fun isRance10UidSupported(): Boolean =
        targetGameId == GameCatalog.ID_RANCE10 && !isCnPatch

    private fun updateUidCard(target: Item, isBusy: Boolean) {
        val card = findViewById<View>(R.id.mod_mgr_uid_card) ?: return
        if (!isRance10UidSupported()) {
            card.visibility = View.GONE
            return
        }
        card.visibility = View.VISIBLE
        val state = Rance10UidManager.readState(target.path)
        val valueView = findViewById<TextView>(R.id.mod_mgr_uid_value)
        val statusView = findViewById<TextView>(R.id.mod_mgr_uid_status)

        valueView.text = when {
            state.isLaunchConfigConflict -> getString(R.string.mod_mgr_uid_conflict)
            state.uid != null -> getString(R.string.mod_mgr_uid_value_format, state.uid)
            state.isMalformedUidFile -> getString(R.string.mod_mgr_uid_malformed)
            else -> getString(R.string.mod_mgr_uid_unset)
        }
        statusView.text = when {
            state.isBoundLocally -> getString(R.string.mod_mgr_uid_bind_cached, state.boundUid ?: "")
            state.boundUid != null -> getString(R.string.mod_mgr_uid_bind_mismatch, state.boundUid)
            else -> getString(R.string.mod_mgr_uid_bind_none)
        }
        card.isEnabled = !isBusy
        findViewById<Button>(R.id.btn_mod_mgr_uid_open).isEnabled = !isBusy
    }

    private fun openRance10UidManager() {
        if (!isRance10UidSupported()) return
        if (gameList.installState is InstallState.Installing || gameList.isRestoringMod) return
        val target = currentTarget ?: return
        startActivity(
            Intent(this, Rance10UidManagerActivity::class.java).apply {
                putExtra(Rance10UidManagerActivity.EXTRA_GAME_PATH, target.path.path)
                putExtra(Rance10UidManagerActivity.EXTRA_GAME_ID, targetGameId)
            }
        )
    }

    private fun showOtherInstallBusyToast() {
        Toast.makeText(
            this,
            GamepadBridge.tr(
                this,
                "后台正在进行其他安装任务，请稍候",
                "別のインストールタスクが進行中です",
                "Another installation is currently in progress"
            ),
            Toast.LENGTH_SHORT
        ).show()
    }

    private fun showSwitchGameDialog() {
        val candidates = overlayGameItems()
        if (gameList.installState is InstallState.Installing || gameList.isRestoringMod || candidates.isEmpty()) return
        val fallbackTag = if (isCnPatch) "CN" else "MOD"
        val names = Array(candidates.size) { idx ->
            val it = candidates[idx]
            val ver = if (gameList.hasInstalledMod(it)) {
                val info = gameList.getInstalledModInfo(it)
                val v = info?.version?.takeIf { s -> s.isNotBlank() } ?: fallbackTag
                val g = info?.group?.takeIf { s -> s.isNotBlank() }
                if (!isCnPatch && g != null && !g.equals(v, ignoreCase = true)) "$g · $v" else v
            } else if (descriptor.supportsMultiInstance) {
                getString(R.string.hub_instance_vanilla_tag)
            } else {
                null
            }
            if (ver != null) "${it.path.name} · $ver" else it.path.name
        }
        val curIdx = candidates.indexOfFirst { it.path.path == currentTargetPath }.coerceAtLeast(0)
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.mod_select_game_title)
                .setSingleChoiceItems(names, curIdx) { dlg, which ->
                    if (which in candidates.indices) {
                        val chosen = candidates[which]
                        currentTarget = chosen
                        currentTargetPath = chosen.path.path
                        userPickedGroup = false
                        syncSelectedGroupWithInstalled(forceAuto = true)
                        updateUi()
                    }
                    dlg.dismiss()
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun showLocalModInstallDialog() {
        if (gameList.isRestoringMod) return
        if (gameList.installState is InstallState.Installing) {
            if (isInstallingCurrentTarget()) {
                gameList.restoreInstallProgress()
                renderInstallState(gameList.installState)
            } else {
                showOtherInstallBusyToast()
            }
            return
        }
        val options = arrayOf(
            getString(R.string.mod_opt_zip),
            getString(R.string.mod_opt_dir)
        )
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(if (isCnPatch) R.string.cn_patch_local_dialog_title else R.string.mod_local_dialog_title)
                .setItems(options) { _, which ->
                    when (which) {
                        0 -> {
                            val chooseTitle = getString(
                                if (isCnPatch) R.string.cn_patch_choose_zip else R.string.mod_choose_zip
                            )
                            if (!DocumentPickerLauncher.launch(
                                    this,
                                    REQ_MOD_LOCAL_ARCHIVE,
                                    allowMultiple = false,
                                    fallbackChooserTitle = chooseTitle
                                )
                            ) {
                                DocumentPickerLauncher.showUnavailable(this)
                            }
                        }
                        1 -> {
                            if (!FolderPickerLauncher.launch(
                                    this,
                                    REQ_MOD_LOCAL_DIR,
                                    allowWrite = false,
                                    persistable = false
                                )
                            ) {
                                FolderPickerLauncher.showUnavailable(this)
                            }
                        }
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun onPrimaryUpdateClicked() {
        if (gameList.isRestoringMod) return
        if (gameList.installState is InstallState.Installing) {
            if (isInstallingCurrentTarget()) {
                gameList.restoreInstallProgress()
                renderInstallState(gameList.installState)
            } else {
                showOtherInstallBusyToast()
            }
            return
        }
        if (!isOnlineModCatalogEnabled()) return
        if (catalogLoadError && releases.isEmpty()) {
            loadCatalog()
            return
        }
        val target = currentTarget ?: return
        val hasMod = gameList.hasInstalledMod(target)
        val installed = gameList.getInstalledModInfo(target)
        val canRestore = gameList.canRestoreVanilla(target)
        val plan = OnlineInstaller.computeUpdatePlan(visibleReleases(), hasMod, installed, canRestore = canRestore)
            ?: return
        executeSteps(plan.steps)
    }

    private fun confirmRestoreVanilla() {
        val target = currentTarget ?: return
        if (gameList.installState is InstallState.Installing || gameList.isRestoringMod) return
        if (!gameList.canRestoreVanilla(target)) return
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(if (isCnPatch) R.string.action_uninstall_cn_patch else R.string.action_uninstall_mod)
                .setMessage(if (isCnPatch) R.string.cn_patch_mgr_restore_confirm else R.string.mod_mgr_restore_confirm)
                .setPositiveButton(R.string.ok) { _, _ ->
                    ensureGameNotRunning(this) {
                        startRestoreVanillaAsync()
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun startRestoreVanillaAsync() {
        val target = currentTarget ?: return
        if (gameList.installState is InstallState.Installing || gameList.isRestoringMod) return
        val restoredToastRes = if (isCnPatch) R.string.cn_patch_restored_toast else R.string.mod_restored_toast
        val appCtx = AppSettings.wrapThemeContext(applicationContext)
        val started = gameList.launchRestoreMod(target) { ok ->
            if (!isFinishing && !isDestroyed) {
                dismissRestoreProgressDialog()
                rebindCurrentTarget()
                updateUi()
            }
            if (ok) {
                Toast.makeText(appCtx, restoredToastRes, Toast.LENGTH_SHORT).show()
            } else {
                Toast.makeText(appCtx, R.string.error, Toast.LENGTH_SHORT).show()
            }
        }
        if (started) {
            showRestoreProgressDialog()
            updateUi()
        }
    }

    private fun showRestoreProgressDialog() {
        if (isFinishing || isDestroyed) return
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        if (restoreProgressDialog == null) {
            restoreProgressDialog = Dialog(this).apply {
                setTitle(if (isCnPatch) R.string.action_uninstall_cn_patch else R.string.action_uninstall_mod)
                setCancelable(false)
                setContentView(R.layout.progress_dialog)
                findViewById<View>(R.id.action_bar)?.visibility = View.GONE
                findViewById<ProgressBar>(R.id.progress_bar)?.visibility = View.GONE
                findViewById<TextView>(R.id.text)?.text = GamepadBridge.tr(
                    this@ModManagerActivity,
                    "正在还原原版文件…",
                    "バニラファイルを復元中…",
                    "Restoring vanilla files…"
                )
                show()
                UiKit.tintProgressDialog(this, descriptor.accentColor)
            }
            scope.launch {
                while (gameList.isRestoringMod) {
                    kotlinx.coroutines.delay(150)
                }
                if (!isFinishing && !isDestroyed && restoreProgressDialog != null) {
                    dismissRestoreProgressDialog()
                    rebindCurrentTarget()
                    updateUi()
                }
            }
        }
    }

    private fun dismissRestoreProgressDialog() {
        val dlg = restoreProgressDialog
        restoreProgressDialog = null
        safeDismiss(dlg)
        if (progressDialog == null) {
            window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        }
    }

    private fun showReleaseDetailDialog(index: Int) {
        val target = currentTarget ?: return
        if (gameList.isRestoringMod) return
        if (gameList.installState is InstallState.Installing) {
            if (isInstallingCurrentTarget()) {
                gameList.restoreInstallProgress()
                renderInstallState(gameList.installState)
            } else {
                showOtherInstallBusyToast()
            }
            return
        }
        val visible = visibleReleases()
        if (index !in visible.indices) return
        val entry = visible[index]
        val hasMod = gameList.hasInstalledMod(target)
        val installed = gameList.getInstalledModInfo(target)
        val canRestore = gameList.canRestoreVanilla(target)
        val switchingGroup = hasMod && OnlineInstaller.groupsConflict(entry.group, installed?.group)
        val switchBlockedByNoBackup = switchingGroup && !canRestore
        val installedIdx = if (hasMod) OnlineInstaller.matchInstalledIndex(visible, installed) else -1
        val isPatchDowngrade = entry.isPatch && hasMod && !switchingGroup && installedIdx in 0 until index
        val hasMatchingBase = OnlineInstaller.hasMatchingBaseForPatch(visible, index, hasMod, installed)
        val comboSteps = if (entry.isPatch) {
            OnlineInstaller.computeStepsForSelectedRelease(
                releases = visible,
                targetIdx = index,
                hasMod = hasMod,
                installed = installed,
                includeBaseForPatch = true,
                canRestore = canRestore
            )
        } else {
            emptyList()
        }
        val patchOnlySteps = if (entry.isPatch) {
            OnlineInstaller.computeStepsForSelectedRelease(
                releases = visible,
                targetIdx = index,
                hasMod = hasMod,
                installed = installed,
                includeBaseForPatch = false,
                canRestore = canRestore
            )
        } else {
            emptyList()
        }

        val msg = buildString {
            if (entry.group.isNotBlank()) {
                append(getString(R.string.mod_mgr_detail_group, entry.group)).append("\n")
            }
            append(getString(R.string.mod_mgr_detail_file, entry.fileName))
            val sizeStr = OnlineInstaller.formatSize(entry.expectedSize)
            if (sizeStr.isNotEmpty()) {
                append("\n").append(getString(R.string.mod_mgr_detail_size, sizeStr))
            }
            if (entry.formattedDate.isNotEmpty()) {
                append("\n").append(getString(R.string.mod_mgr_detail_date, entry.formattedDate))
            }
            append("\n")
            if (entry.isPatch) {
                val base = entry.baseVersion ?: "-"
                append(getString(R.string.mod_mgr_detail_type_patch, base))
            } else {
                append(
                    getString(
                        if (isCnPatch) R.string.cn_patch_mgr_detail_type_full else R.string.mod_mgr_detail_type_full
                    )
                )
            }
            if (switchBlockedByNoBackup) {
                append("\n\n")
                append(getString(R.string.mod_mgr_switch_requires_vanilla))
            } else if (isPatchDowngrade) {
                append("\n\n")
                append(
                    GamepadBridge.tr(
                        this@ModManagerActivity,
                        "当前已安装更新版本的补丁，不能直接覆盖旧补丁，需要完整重装基础包及目标补丁。",
                        "より新しいパッチが導入済みのため、旧パッチのみの適用はできません。ベースと対象パッチの完全再インストールが必要です。",
                        "A newer patch is currently installed. Applying an older patch directly is disabled; use a full base + patch reinstall instead."
                    )
                )
            } else if (entry.isPatch && !hasMatchingBase && !entry.baseVersion.isNullOrBlank()) {
                append("\n\n")
                append(getString(R.string.mod_mgr_patch_combo_hint, entry.baseVersion))
            }
            if (entry.changelog.isNotBlank()) {
                append("\n\n")
                append(entry.changelog)
            }
        }

        val builder = AlertDialog.Builder(this)
            .setTitle(entry.version)
            .setMessage(msg)
            .setNegativeButton(R.string.cancel, null)

        if (switchBlockedByNoBackup) {
            // Cannot safely switch MOD series in place without a recoverable vanilla baseline.
        } else if (!entry.isPatch) {
            val posLabel = when {
                hasMod && installedIdx == index -> getString(R.string.mod_mgr_action_reinstall)
                switchingGroup -> getString(R.string.mod_mgr_btn_switch_series)
                hasMod -> getString(R.string.mod_mgr_action_switch)
                else -> getString(R.string.mod_mgr_action_install)
            }
            builder.setPositiveButton(posLabel) { _, _ ->
                executeSteps(listOf(entry))
            }
        } else if (switchingGroup || isPatchDowngrade) {
            // Across conflicting MOD series or when downgrading below a newer installed patch,
            // only allow full base+patch reinstall; never patch-only overlay.
            if (comboSteps.size > 1) {
                val labelRes = if (isPatchDowngrade) {
                    R.string.mod_mgr_action_combo_reinstall
                } else {
                    R.string.mod_mgr_action_combo_install
                }
                builder.setPositiveButton(labelRes) { _, _ ->
                    executeSteps(comboSteps)
                }
            }
        } else {
            val patchSteps = patchOnlySteps.ifEmpty { listOf(entry) }
            if (hasMatchingBase) {
                val posLabel = if (installedIdx == index) {
                    getString(R.string.mod_mgr_action_reinstall_patch)
                } else {
                    getString(R.string.mod_mgr_action_apply_patch)
                }
                builder.setPositiveButton(posLabel) { _, _ ->
                    executeSteps(patchSteps)
                }
                if (comboSteps.size > 1) {
                    builder.setNeutralButton(R.string.mod_mgr_action_combo_reinstall) { _, _ ->
                        executeSteps(comboSteps)
                    }
                }
            } else if (comboSteps.size > 1) {
                builder.setPositiveButton(R.string.mod_mgr_action_combo_install) { _, _ ->
                    executeSteps(comboSteps)
                }
                builder.setNeutralButton(R.string.mod_mgr_action_patch_only) { _, _ ->
                    executeSteps(patchSteps)
                }
            } else {
                builder.setPositiveButton(R.string.mod_mgr_action_apply_patch) { _, _ ->
                    executeSteps(patchSteps)
                }
            }
        }

        trackDialog(builder.show())
    }

    private fun executeSteps(steps: List<ModReleaseEntry>) {
        if (!isOnlineModCatalogEnabled()) return
        if (steps.isEmpty() || gameList.installState is InstallState.Installing || gameList.isRestoringMod) return
        ensureGameNotRunning(this) {
            InstallForegroundService.requestNotificationPermissionIfNeeded(this)
            if (!rebindCurrentTarget()) return@ensureGameNotRunning
            val target = currentTarget ?: return@ensureGameNotRunning
            gameList.installOnlineModPlan(target, steps)
            renderInstallState(gameList.installState)
        }
    }

    override fun onInstallProgress(path: String) {
        val now = android.os.SystemClock.uptimeMillis()
        if (now - lastProgressRenderMs < 80L) return
        lastProgressRenderMs = now
        val state = gameList.installState
        if (state is InstallState.Installing) {
            if (!isInstallingCurrentTarget() || gameList.isProgressMinimized) {
                dismissProgressDialog()
            } else {
                showProgressDialog(
                    progress = state.progress,
                    permille = state.permille,
                    cancellable = state.cancellable,
                    resumable = state.resumable
                )
            }
        } else {
            renderInstallState(state)
        }
    }

    override fun onInstallSuccess() {
        renderInstallState(gameList.installState)
    }

    override fun onInstallCancelled() {
        renderInstallState(gameList.installState)
    }

    override fun onInstallFailure(msgId: Int) {
        renderInstallState(gameList.installState)
    }

    private fun renderInstallState(state: InstallState) {
        if (isFinishing || isDestroyed) return
        when (state) {
            InstallState.Idle -> {
                dismissProgressDialog()
                updateUi()
            }
            is InstallState.Installing -> {
                updateUi()
                if (!isInstallingCurrentTarget() || gameList.isProgressMinimized) {
                    dismissProgressDialog()
                } else {
                    showProgressDialog(
                        progress = state.progress,
                        permille = state.permille,
                        cancellable = state.cancellable,
                        resumable = state.resumable
                    )
                }
            }
            InstallState.Succeeded -> {
                dismissProgressDialog()
                rebindCurrentTarget()
                updateUi()
                Toast.makeText(this, R.string.install_done_toast, Toast.LENGTH_SHORT).show()
                gameList.consumeInstallResult()
            }
            is InstallState.Cancelled -> {
                dismissProgressDialog()
                rebindCurrentTarget()
                updateUi()
                if (state.paused) {
                    Toast.makeText(this, R.string.online_download_paused_toast, Toast.LENGTH_LONG).show()
                } else {
                    Toast.makeText(this, R.string.install_cancelled_toast, Toast.LENGTH_SHORT).show()
                }
                gameList.consumeInstallResult()
            }
            is InstallState.Failed -> {
                dismissProgressDialog()
                rebindCurrentTarget()
                updateUi()
                gameList.consumeInstallResult()
                trackDialog(
                    AlertDialog.Builder(this)
                        .setTitle(R.string.error)
                        .setMessage(state.msgId)
                        .setPositiveButton(R.string.ok, null)
                        .show()
                )
            }
        }
    }

    private fun showProgressDialog(
        progress: String? = null,
        permille: Int? = null,
        cancellable: Boolean = false,
        resumable: Boolean = false
    ) {
        if (isFinishing || isDestroyed) return
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        if (progressDialog == null) {
            progressDialog = Dialog(this).apply {
                setTitle(R.string.install_dialog_title)
                setCancelable(false)
                setContentView(R.layout.progress_dialog)
                findViewById<Button>(R.id.btn_bg_install)?.setOnClickListener {
                    gameList.minimizeInstallProgress()
                    dismissProgressDialog()
                    updateUi()
                    InstallForegroundService.requestNotificationPermissionIfNeeded(
                        this@ModManagerActivity,
                        forceIfRationale = true
                    )
                    Toast.makeText(
                        this@ModManagerActivity,
                        R.string.install_background_toast,
                        Toast.LENGTH_SHORT
                    ).show()
                }
                findViewById<Button>(R.id.btn_pause_install)?.setOnClickListener {
                    gameList.pauseInstall()
                }
                findViewById<Button>(R.id.btn_cancel_install)?.setOnClickListener {
                    gameList.cancelInstall()
                }
                show()
                UiKit.tintProgressDialog(this, descriptor.accentColor)
            }
        }
        val dlg = progressDialog ?: return
        progress?.let {
            dlg.findViewById<TextView>(R.id.text)?.text = getString(R.string.install_progress, it)
        }
        val bar = dlg.findViewById<ProgressBar>(R.id.progress_bar)
        if (bar != null) {
            if (permille != null) {
                bar.visibility = View.VISIBLE
                bar.progress = permille.coerceIn(0, 1000)
            } else {
                bar.visibility = View.GONE
            }
        }
        val pauseBtn = dlg.findViewById<Button>(R.id.btn_pause_install)
        if (pauseBtn != null) {
            pauseBtn.visibility = if (cancellable && resumable) View.VISIBLE else View.GONE
        }
        val cancelBtn = dlg.findViewById<Button>(R.id.btn_cancel_install)
        if (cancelBtn != null) {
            cancelBtn.visibility = if (cancellable) View.VISIBLE else View.GONE
            cancelBtn.setText(R.string.cancel)
        }
    }

    private fun dismissProgressDialog() {
        val dlg = progressDialog
        progressDialog = null
        safeDismiss(dlg)
        if (restoreProgressDialog == null) {
            window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        }
    }

    private inner class ModReleaseAdapter : BaseAdapter() {
        private inner class BoundRow(
            val entry: ModReleaseEntry,
            val tags: List<UiKit.Chip>,
            val metaText: String
        )

        private inner class ViewHolder(
            val title: TextView,
            val chip1: TextView?,
            val chip2: TextView?,
            val chip3: TextView?,
            val meta: TextView
        )

        var accentColor: Int? = null
        private val inflater: LayoutInflater = LayoutInflater.from(this@ModManagerActivity)
        private var rows: List<BoundRow> = emptyList()

        fun rebuild(visible: List<ModReleaseEntry>) {
            if (visible.isEmpty()) {
                rows = emptyList()
                notifyDataSetChanged()
                return
            }
            val target = currentTarget
            val hasMod = target != null && gameList.hasInstalledMod(target)
            val installed = if (target != null) gameList.getInstalledModInfo(target) else null
            val installedIdx = if (hasMod) OnlineInstaller.matchInstalledIndex(visible, installed) else -1
            val installedBaseVerKey = installed?.baseVersion?.takeIf { it.isNotBlank() }?.let {
                OnlineInstaller.normalizeModVersionKey(it)
            }
            val latestLabel = getString(R.string.mod_mgr_tag_latest)
            val installedLabel = getString(R.string.mod_mgr_tag_installed)
            val baseLabel = getString(R.string.mod_mgr_tag_base)
            val patchLabel = getString(R.string.mod_mgr_tag_patch)

            val built = ArrayList<BoundRow>(visible.size)
            for (position in visible.indices) {
                val entry = visible[position]
                val isCurrent = hasMod && installedIdx == position
                val isCurrentBase = hasMod && !isCurrent && !entry.isPatch && installed != null &&
                    !OnlineInstaller.groupsConflict(entry.group, installed.group) && (
                    (installed.baseFileId > 0 && installed.baseFileId == entry.fileId) ||
                        (installedBaseVerKey != null &&
                            installedBaseVerKey == OnlineInstaller.normalizeModVersionKey(entry.version))
                    )

                val tags = ArrayList<UiKit.Chip>(3)
                if (position == 0) {
                    tags.add(UiKit.Chip(latestLabel, UiKit.Tone.PRIMARY))
                }
                if (isCurrent) {
                    tags.add(UiKit.Chip(installedLabel, UiKit.Tone.SUCCESS))
                } else if (isCurrentBase) {
                    tags.add(UiKit.Chip(baseLabel, UiKit.Tone.SUCCESS))
                }
                if (entry.isPatch) {
                    tags.add(UiKit.Chip(patchLabel, UiKit.Tone.NEUTRAL))
                }

                val metaParts = ArrayList<String>(4)
                val sizeStr = OnlineInstaller.formatSize(entry.expectedSize)
                if (sizeStr.isNotEmpty()) {
                    metaParts.add(sizeStr)
                }
                if (entry.formattedDate.isNotEmpty()) {
                    metaParts.add(entry.formattedDate)
                }
                if (entry.isPatch && !entry.baseVersion.isNullOrBlank()) {
                    metaParts.add(getString(R.string.mod_mgr_based_on, entry.baseVersion))
                }
                metaParts.add(entry.fileName)

                built.add(BoundRow(entry, tags, metaParts.joinToString(" · ")))
            }
            rows = built
            notifyDataSetChanged()
        }

        override fun getCount(): Int = rows.size
        override fun getItem(position: Int): ModReleaseEntry = rows[position].entry
        override fun getItemId(position: Int): Long = rows[position].entry.fileId.toLong()

        override fun getView(position: Int, convertView: View?, parent: ViewGroup?): View {
            val view: View
            val holder: ViewHolder
            if (convertView != null && convertView.tag is ViewHolder) {
                view = convertView
                holder = view.tag as ViewHolder
            } else {
                view = inflater.inflate(R.layout.list_item_entry, parent, false)
                holder = ViewHolder(
                    title = view.findViewById(R.id.title),
                    chip1 = view.findViewById(R.id.chip1),
                    chip2 = view.findViewById(R.id.chip2),
                    chip3 = view.findViewById(R.id.chip3),
                    meta = view.findViewById(R.id.meta)
                )
                view.tag = holder
            }
            val row = rows[position]
            holder.title.text = row.entry.version
            UiKit.bindChips(view, row.tags)
            val customAccent = accentColor
            if (customAccent != null) {
                val chipViews = arrayOf(holder.chip1, holder.chip2, holder.chip3)
                for ((idx, tag) in row.tags.withIndex()) {
                    if (tag.tone == UiKit.Tone.PRIMARY) {
                        chipViews.getOrNull(idx)?.let { UiKit.styleAccentChip(it, customAccent) }
                    }
                }
            }
            holder.meta.text = row.metaText
            return view
        }
    }
}
