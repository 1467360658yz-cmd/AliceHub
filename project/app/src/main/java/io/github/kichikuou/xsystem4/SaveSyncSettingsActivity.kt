package io.github.kichikuou.xsystem4

import android.app.AlertDialog
import android.app.Dialog
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.text.InputType
import android.text.TextUtils
import android.view.Gravity
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.view.animation.PathInterpolator
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Switch
import android.widget.TextView
import android.window.OnBackInvokedCallback
import android.window.OnBackInvokedDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Two-level secondary settings screen for multi-protocol save sync
 * (SMB / SFTP / WebDAV / FTP(S) / NFS).
 *
 * Level 1 lists the 5 protocols; tapping a protocol drills into Level 2
 * to configure toggles, server credentials, and run test/sync actions.
 */
class SaveSyncSettingsActivity : ThemedActivity() {

    companion object {
        private const val STATE_EDITING_PROTOCOL = "STATE_SYNC_EDITING_PROTOCOL"
        private const val ENTER_ANIM_DURATION_MS = 240L
        private const val EXIT_ANIM_DURATION_MS = 180L
    }

    private enum class TransitionDir { NONE, FORWARD, BACKWARD }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val trackedDialogs = mutableListOf<Dialog>()
    private lateinit var contentHost: FrameLayout
    private var editingProtocol: SyncProtocol? = null
    private var activeJob: Job? = null
    private var activeCancel: WebDavCancelHandle? = null
    private var backInvokedCallback: Any? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        contentHost = FrameLayout(this).apply {
            layoutParams = ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
            setBackgroundColor(getColor(R.color.ui_bg))
        }
        setContentView(contentHost)

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            val cb = OnBackInvokedCallback { handleBackNavigation() }
            backInvokedCallback = cb
            onBackInvokedDispatcher.registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT,
                cb
            )
        }

        val savedProto = savedInstanceState?.getString(STATE_EDITING_PROTOCOL)
        editingProtocol = savedProto?.let { SyncProtocol.fromId(it) }
        renderCurrentLevel()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        editingProtocol?.let { outState.putString(STATE_EDITING_PROTOCOL, it.id) }
    }

    override fun onDestroy() {
        cancelActiveWork()
        dismissTrackedDialogs()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            (backInvokedCallback as? OnBackInvokedCallback)?.let {
                try {
                    onBackInvokedDispatcher.unregisterOnBackInvokedCallback(it)
                } catch (_: Throwable) {
                }
            }
            backInvokedCallback = null
        }
        scope.cancel()
        super.onDestroy()
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            handleBackNavigation()
            return true
        }
        return super.onOptionsItemSelected(item)
    }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        handleBackNavigation()
    }

    internal fun handleBackNavigation() {
        if (editingProtocol != null) {
            cancelActiveWork()
            dismissTrackedDialogs()
            editingProtocol = null
            renderCurrentLevel(TransitionDir.BACKWARD)
        } else {
            finish()
        }
    }

    private fun cancelActiveWork() {
        activeCancel?.cancel()
        activeCancel = null
        activeJob?.cancel()
        activeJob = null
    }

    private fun trackDialog(dlg: Dialog) {
        HighRefreshRate.apply(dlg)
        trackedDialogs.removeAll { !it.isShowing }
        trackedDialogs.add(dlg)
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

    private fun shouldAnimateTransitions(): Boolean {
        if (contentHost.width <= 0) return false
        return try {
            Settings.Global.getFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f) > 0f
        } catch (_: Throwable) {
            true
        }
    }

    private fun clearIdsForExit(view: View) {
        view.id = View.NO_ID
        view.isClickable = false
        view.isFocusable = false
        if (view is ViewGroup) {
            for (i in 0 until view.childCount) {
                clearIdsForExit(view.getChildAt(i))
            }
        }
    }

    private fun renderCurrentLevel(dir: TransitionDir = TransitionDir.NONE) {
        val proto = editingProtocol
        val incoming: View = if (proto == null) {
            title = getString(R.string.settings_webdav_sync)
            buildProtocolListView()
        } else {
            title = "${proto.displayName} · ${getString(R.string.settings_webdav_sync)}"
            buildProtocolConfigView(proto)
        }

        val outgoing = if (contentHost.childCount > 0) contentHost.getChildAt(contentHost.childCount - 1) else null
        if (dir == TransitionDir.NONE || outgoing == null || !shouldAnimateTransitions()) {
            for (i in 0 until contentHost.childCount) {
                contentHost.getChildAt(i).animate().cancel()
            }
            contentHost.removeAllViews()
            contentHost.addView(incoming)
            return
        }

        // Remove any older already-exiting ghost layers before starting the new transition.
        while (contentHost.childCount > 1) {
            val stale = contentHost.getChildAt(0)
            stale.animate().cancel()
            contentHost.removeViewAt(0)
        }
        outgoing.animate().cancel()
        clearIdsForExit(outgoing)

        val rtlSign = if (contentHost.layoutDirection == View.LAYOUT_DIRECTION_RTL) -1f else 1f
        val width = contentHost.width.toFloat()
        val enterOffset = (if (dir == TransitionDir.FORWARD) width * 0.26f else -width * 0.22f) * rtlSign
        val exitOffset = (if (dir == TransitionDir.FORWARD) -width * 0.20f else width * 0.24f) * rtlSign

        incoming.alpha = 0f
        incoming.translationX = enterOffset
        contentHost.addView(incoming)

        outgoing.animate()
            .alpha(0f)
            .translationX(exitOffset)
            .setDuration(EXIT_ANIM_DURATION_MS)
            .setInterpolator(PathInterpolator(0.4f, 0f, 1f, 1f))
            .withEndAction { contentHost.removeView(outgoing) }
            .start()

        incoming.animate()
            .alpha(1f)
            .translationX(0f)
            .setDuration(ENTER_ANIM_DURATION_MS)
            .setInterpolator(PathInterpolator(0.2f, 0f, 0f, 1f))
            .start()
    }

    private fun protocolColor(p: SyncProtocol): Int = when (p) {
        SyncProtocol.SMB -> Color.parseColor("#1976D2")
        SyncProtocol.SFTP -> Color.parseColor("#2E7D32")
        SyncProtocol.WEBDAV -> Color.parseColor("#F57C00")
        SyncProtocol.FTP -> Color.parseColor("#8E24AA")
        SyncProtocol.NFS -> Color.parseColor("#0097A7")
    }

    private fun protocolBadgeText(p: SyncProtocol): String = when (p) {
        SyncProtocol.SMB -> "SMB"
        SyncProtocol.SFTP -> "SSH"
        SyncProtocol.WEBDAV -> "DAV"
        SyncProtocol.FTP -> "FTP"
        SyncProtocol.NFS -> "NFS"
    }

    private fun protocolDescRes(p: SyncProtocol): Int = when (p) {
        SyncProtocol.SMB -> R.string.sync_proto_smb_desc
        SyncProtocol.SFTP -> R.string.sync_proto_sftp_desc
        SyncProtocol.WEBDAV -> R.string.sync_proto_webdav_desc
        SyncProtocol.FTP -> R.string.sync_proto_ftp_desc
        SyncProtocol.NFS -> R.string.sync_proto_nfs_desc
    }

    private fun buildProtocolListView(): View {
        val accent = UiKit.primaryColor(this)
        val saved = WebDavSaveSync.loadConfigSummary(this)
        val padH = resources.getDimensionPixelSize(R.dimen.ui_screen_padding_h)

        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(padH, UiKit.dpInt(this@SaveSyncSettingsActivity, 12), padH, UiKit.dpInt(this@SaveSyncSettingsActivity, 28))
        }

        container.addView(TextView(this).apply {
            setText(R.string.sync_protocols_section)
            textSize = 12.5f
            setTextColor(getColor(R.color.ui_text_secondary))
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                marginStart = UiKit.dpInt(this@SaveSyncSettingsActivity, 4)
                bottomMargin = UiKit.dpInt(this@SaveSyncSettingsActivity, 8)
            }
        })

        val protocolCard = LinearLayout(this).apply {
            id = R.id.sync_protocol_picker
            orientation = LinearLayout.VERTICAL
            setBackgroundResource(R.drawable.bg_card)
            clipToOutline = true
        }

        val activeBadgeBg = Color.argb(28, Color.red(accent), Color.green(accent), Color.blue(accent))
        val activeBadgeFg = UiKit.accentOnSurface(this, accent)

        SyncProtocol.UI_ORDER.forEachIndexed { idx, proto ->
            if (idx > 0) {
                protocolCard.addView(View(this).apply {
                    setBackgroundColor(getColor(R.color.ui_divider))
                    layoutParams = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 1).apply {
                        marginStart = UiKit.dpInt(this@SaveSyncSettingsActivity, 62)
                    }
                })
            }

            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 14),
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 13),
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 12),
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 13)
                )
                setBackgroundResource(R.drawable.bg_row_action)
                isClickable = true
                isFocusable = true
            }

            val badge = TextView(this).apply {
                text = protocolBadgeText(proto)
                textSize = 11f
                typeface = Typeface.DEFAULT_BOLD
                setTextColor(Color.WHITE)
                gravity = Gravity.CENTER
                background = GradientDrawable().apply {
                    setColor(protocolColor(proto))
                    cornerRadius = UiKit.dpInt(this@SaveSyncSettingsActivity, 10).toFloat()
                }
                layoutParams = LinearLayout.LayoutParams(
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 38),
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 38)
                ).apply { marginEnd = UiKit.dpInt(this@SaveSyncSettingsActivity, 12) }
            }

            val col = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                    marginEnd = UiKit.dpInt(this@SaveSyncSettingsActivity, 8)
                }
            }
            val titleRow = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }
            titleRow.addView(TextView(this).apply {
                text = proto.displayName
                textSize = 15.5f
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                setTextColor(getColor(R.color.ui_text_primary))
            })
            if (saved.isConfigured && saved.protocol == proto) {
                val statusRes = when {
                    !saved.enabled -> R.string.webdav_status_disabled
                    saved.autoSync -> R.string.webdav_status_auto
                    else -> R.string.webdav_status_manual
                }
                titleRow.addView(TextView(this).apply {
                    setText(statusRes)
                    textSize = 11f
                    typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                    setTextColor(activeBadgeFg)
                    setPadding(
                        UiKit.dpInt(this@SaveSyncSettingsActivity, 7),
                        UiKit.dpInt(this@SaveSyncSettingsActivity, 2),
                        UiKit.dpInt(this@SaveSyncSettingsActivity, 7),
                        UiKit.dpInt(this@SaveSyncSettingsActivity, 2)
                    )
                    background = GradientDrawable().apply {
                        setColor(activeBadgeBg)
                        cornerRadius = UiKit.dpInt(this@SaveSyncSettingsActivity, 99).toFloat()
                    }
                    layoutParams = LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    ).apply { marginStart = UiKit.dpInt(this@SaveSyncSettingsActivity, 8) }
                })
            }
            col.addView(titleRow)
            col.addView(TextView(this).apply {
                setText(protocolDescRes(proto))
                textSize = 12.5f
                setTextColor(getColor(R.color.ui_text_secondary))
                maxLines = 2
                ellipsize = TextUtils.TruncateAt.END
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply { topMargin = UiKit.dpInt(this@SaveSyncSettingsActivity, 2) }
            })

            val chevron = ImageView(this).apply {
                setImageResource(R.drawable.ic_chevron_right)
                imageTintList = ColorStateList.valueOf(getColor(R.color.ui_text_tertiary))
                layoutParams = LinearLayout.LayoutParams(
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 20),
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 20)
                )
            }

            row.addView(badge)
            row.addView(col)
            row.addView(chevron)
            row.setOnClickListener {
                editingProtocol = proto
                renderCurrentLevel(TransitionDir.FORWARD)
            }
            protocolCard.addView(row)
        }

        container.addView(protocolCard)

        return ScrollView(this).apply {
            isFillViewport = true
            addView(container)
        }
    }

    private fun buildProtocolConfigView(proto: SyncProtocol): View {
        val saved = WebDavSaveSync.loadConfig(this)
        val sameProtocol = saved.isConfigured && saved.protocol == proto
        val accent = UiKit.primaryColor(this)
        val padH = resources.getDimensionPixelSize(R.dimen.ui_screen_padding_h)
        val cardPad = UiKit.dpInt(this, 16)
        val gap = UiKit.dpInt(this, 10)

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(padH, UiKit.dpInt(this@SaveSyncSettingsActivity, 12), padH, UiKit.dpInt(this@SaveSyncSettingsActivity, 28))
        }

        fun makeCard(): LinearLayout = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundResource(R.drawable.bg_card)
            setPadding(cardPad, cardPad, cardPad, cardPad)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = UiKit.dpInt(this@SaveSyncSettingsActivity, 12) }
        }

        fun makeFieldLabel(textRes: Int, isFirst: Boolean = false): TextView = TextView(this).apply {
            setText(textRes)
            textSize = 12f
            setTextColor(getColor(R.color.ui_text_secondary))
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { if (!isFirst) topMargin = gap }
        }

        fun makeInput(hintRes: Int, initialText: String, inputTypeFlags: Int): EditText = EditText(this).apply {
            setHint(hintRes)
            setText(initialText)
            inputType = inputTypeFlags
            isSingleLine = true
            textSize = 14.5f
            setTextColor(getColor(R.color.ui_text_primary))
            setHintTextColor(getColor(R.color.ui_text_tertiary))
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        }

        fun makeSwitchRow(titleRes: Int, subtitleRes: Int?, checked: Boolean): Pair<LinearLayout, Switch> {
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(0, UiKit.dpInt(this@SaveSyncSettingsActivity, 4), 0, UiKit.dpInt(this@SaveSyncSettingsActivity, 4))
            }
            val textCol = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                    marginEnd = UiKit.dpInt(this@SaveSyncSettingsActivity, 12)
                }
            }
            textCol.addView(TextView(this).apply {
                setText(titleRes)
                textSize = 14.5f
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                setTextColor(getColor(R.color.ui_text_primary))
            })
            if (subtitleRes != null) {
                textCol.addView(TextView(this).apply {
                    setText(subtitleRes)
                    textSize = 12f
                    setTextColor(getColor(R.color.ui_text_secondary))
                })
            }
            val sw = Switch(this).apply {
                isChecked = checked
                UiKit.tintSwitch(this, accent)
            }
            row.addView(textCol)
            row.addView(sw)
            row.setOnClickListener { sw.toggle() }
            return Pair(row, sw)
        }

        // Card 1: Toggles & game selection
        val optionsCard = makeCard()
        val (enableRow, switchEnable) = makeSwitchRow(
            R.string.webdav_enable,
            null,
            if (sameProtocol) saved.enabled else true
        )
        val (autoRow, switchAuto) = makeSwitchRow(
            R.string.webdav_auto_sync,
            R.string.webdav_auto_sync_desc,
            saved.autoSync
        )
        optionsCard.addView(enableRow)
        optionsCard.addView(autoRow)

        var syncAllGames = saved.syncAllGames
        var selectedGames = LinkedHashSet(saved.selectedGames)

        val gamesValueView = TextView(this).apply {
            textSize = 13.5f
            setTextColor(getColor(R.color.ui_text_secondary))
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { marginEnd = UiKit.dpInt(this@SaveSyncSettingsActivity, 4) }
        }
        fun refreshGamesValue() {
            gamesValueView.text = if (syncAllGames) {
                getString(R.string.webdav_games_all)
            } else {
                getString(R.string.webdav_games_selected, selectedGames.size)
            }
        }
        refreshGamesValue()

        val gamesRow = LinearLayout(this).apply {
            id = R.id.row_webdav_games
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = UiKit.dpInt(this@SaveSyncSettingsActivity, 44)
            setPadding(0, UiKit.dpInt(this@SaveSyncSettingsActivity, 6), 0, UiKit.dpInt(this@SaveSyncSettingsActivity, 6))
            setBackgroundResource(R.drawable.bg_row_action)
            isClickable = true
            isFocusable = true
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = UiKit.dpInt(this@SaveSyncSettingsActivity, 2) }
        }
        gamesRow.addView(TextView(this).apply {
            setText(R.string.webdav_sync_games)
            textSize = 14.5f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            setTextColor(getColor(R.color.ui_text_primary))
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginEnd = UiKit.dpInt(this@SaveSyncSettingsActivity, 8)
            }
        })
        gamesRow.addView(gamesValueView)
        gamesRow.addView(ImageView(this).apply {
            setImageResource(R.drawable.ic_chevron_right)
            imageTintList = ColorStateList.valueOf(getColor(R.color.ui_text_tertiary))
            layoutParams = LinearLayout.LayoutParams(
                UiKit.dpInt(this@SaveSyncSettingsActivity, 18),
                UiKit.dpInt(this@SaveSyncSettingsActivity, 18)
            )
        })
        optionsCard.addView(gamesRow)
        root.addView(optionsCard)

        // Card 2: Server & credentials
        val serverCard = makeCard()
        val urlHintRes = when (proto) {
            SyncProtocol.SMB -> R.string.sync_url_hint_smb
            SyncProtocol.SFTP -> R.string.sync_url_hint_sftp
            SyncProtocol.WEBDAV -> R.string.webdav_server_url_hint
            SyncProtocol.FTP -> R.string.sync_url_hint_ftp
            SyncProtocol.NFS -> R.string.sync_url_hint_nfs
        }
        serverCard.addView(makeFieldLabel(R.string.webdav_server_url, isFirst = true))
        val urlInput = makeInput(
            urlHintRes,
            if (sameProtocol) saved.serverUrl else "",
            InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
        )
        serverCard.addView(urlInput)

        var userInput: EditText? = null
        var passInput: EditText? = null
        if (proto.supportsAuth) {
            serverCard.addView(makeFieldLabel(R.string.webdav_username))
            userInput = makeInput(
                R.string.webdav_username_hint,
                if (sameProtocol) saved.username else "",
                InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
            )
            serverCard.addView(userInput)

            serverCard.addView(makeFieldLabel(R.string.webdav_password))
            val passRow = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }
            val passEdit = EditText(this).apply {
                setHint(if (proto == SyncProtocol.SFTP) R.string.sync_password_hint_sftp else R.string.webdav_password_hint)
                setText(if (sameProtocol) saved.password else "")
                isSingleLine = true
                inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
                textSize = 14.5f
                setTextColor(getColor(R.color.ui_text_primary))
                setHintTextColor(getColor(R.color.ui_text_tertiary))
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
            }
            passInput = passEdit
            var passwordVisible = false
            val togglePassBtn = TextView(this).apply {
                setText(R.string.webdav_show_password)
                textSize = 12.5f
                setTextColor(UiKit.accentOnSurface(this@SaveSyncSettingsActivity, accent))
                setPadding(
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 10),
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 8),
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 4),
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 8)
                )
                setOnClickListener {
                    passwordVisible = !passwordVisible
                    val sel = passEdit.selectionEnd
                    passEdit.inputType = InputType.TYPE_CLASS_TEXT or
                        if (passwordVisible) InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
                        else InputType.TYPE_TEXT_VARIATION_PASSWORD
                    passEdit.typeface = Typeface.DEFAULT
                    if (sel >= 0) passEdit.setSelection(sel)
                    setText(if (passwordVisible) R.string.webdav_hide_password else R.string.webdav_show_password)
                }
            }
            passRow.addView(passEdit)
            passRow.addView(togglePassBtn)
            serverCard.addView(passRow)
        }

        var smbDomainInput: EditText? = null
        if (proto.supportsSmbDomain) {
            serverCard.addView(makeFieldLabel(R.string.sync_smb_domain))
            smbDomainInput = makeInput(
                R.string.sync_smb_domain_hint,
                if (sameProtocol) saved.smbDomain else "",
                InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
            )
            serverCard.addView(smbDomainInput)
        }

        var sshKeyInput: EditText? = null
        var clearSshKeyBtn: TextView? = null
        if (proto.supportsSshKey) {
            val sshKeyHeader = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply { topMargin = gap }
            }
            sshKeyHeader.addView(TextView(this).apply {
                setText(R.string.sync_ssh_key)
                textSize = 12f
                setTextColor(getColor(R.color.ui_text_secondary))
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
            })
            val keyEdit = EditText(this).apply {
                setHint(R.string.sync_ssh_key_hint)
                setText(if (sameProtocol) saved.sshPrivateKey else "")
                inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                minLines = 2
                maxLines = 4
                textSize = 12f
                typeface = Typeface.MONOSPACE
                setTextColor(getColor(R.color.ui_text_primary))
                setHintTextColor(getColor(R.color.ui_text_tertiary))
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                )
            }
            sshKeyInput = keyEdit
            val clearBtn = TextView(this).apply {
                setText(R.string.sync_ssh_key_clear)
                textSize = 12f
                setTextColor(UiKit.accentOnSurface(this@SaveSyncSettingsActivity, accent))
                setPadding(
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 8),
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 4),
                    0,
                    UiKit.dpInt(this@SaveSyncSettingsActivity, 4)
                )
                setOnClickListener { keyEdit.setText("") }
            }
            clearSshKeyBtn = clearBtn
            sshKeyHeader.addView(clearBtn)
            serverCard.addView(sshKeyHeader)
            serverCard.addView(keyEdit)
        }

        var switchTlsInsecure: Switch? = null
        if (proto.supportsTlsInsecure) {
            val (tlsRow, tlsSw) = makeSwitchRow(
                R.string.sync_tls_insecure,
                R.string.sync_tls_insecure_desc,
                if (sameProtocol) saved.tlsInsecure else false
            )
            tlsRow.layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = gap }
            switchTlsInsecure = tlsSw
            serverCard.addView(tlsRow)
        }

        serverCard.addView(makeFieldLabel(R.string.webdav_remote_path))
        val remotePathInput = makeInput(
            R.string.webdav_remote_path_hint,
            saved.remotePath.ifBlank { WebDavConfig.DEFAULT_REMOTE_PATH },
            InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
        )
        serverCard.addView(remotePathInput)
        root.addView(serverCard)

        // Card 3: Actions & status
        val actionsCard = makeCard()
        val btnPadH = UiKit.dpInt(this, 12)
        val btnPadV = UiKit.dpInt(this, 10)
        val btnMinH = UiKit.dpInt(this, 44)

        val actionRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        }
        val btnTest = Button(this, null, 0).apply {
            id = R.id.btn_webdav_test
            setText(R.string.webdav_test_connection)
            textSize = 14f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            gravity = Gravity.CENTER
            isAllCaps = false
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
            minHeight = btnMinH
            minimumHeight = btnMinH
            setPadding(btnPadH, btnPadV, btnPadH, btnPadV)
            UiKit.styleTonalAccentButton(this, accent)
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginEnd = UiKit.dpInt(this@SaveSyncSettingsActivity, 10)
            }
        }
        val btnSyncNow = Button(this, null, 0).apply {
            id = R.id.btn_webdav_sync_now
            setText(R.string.webdav_sync_now)
            textSize = 14f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            gravity = Gravity.CENTER
            isAllCaps = false
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
            minHeight = btnMinH
            minimumHeight = btnMinH
            setPadding(btnPadH, btnPadV, btnPadH, btnPadV)
            UiKit.styleTonalAccentButton(this, accent)
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        }
        actionRow.addView(btnTest)
        actionRow.addView(btnSyncNow)
        actionsCard.addView(actionRow)

        val btnSave = Button(this, null, 0).apply {
            id = R.id.btn_webdav_save
            setText(R.string.webdav_save)
            textSize = 14.5f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            gravity = Gravity.CENTER
            isAllCaps = false
            minHeight = btnMinH
            minimumHeight = btnMinH
            setPadding(btnPadH, btnPadV, btnPadH, btnPadV)
            UiKit.styleFilledAccentButton(this, accent)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = UiKit.dpInt(this@SaveSyncSettingsActivity, 10) }
        }
        actionsCard.addView(btnSave)

        var btnClear: Button? = null
        if (sameProtocol) {
            btnClear = Button(this, null, 0).apply {
                id = R.id.btn_webdav_clear
                setText(R.string.webdav_clear)
                textSize = 14f
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                gravity = Gravity.CENTER
                isAllCaps = false
                minHeight = btnMinH
                minimumHeight = btnMinH
                setPadding(btnPadH, btnPadV, btnPadH, btnPadV)
                setTextColor(getColor(R.color.tone_danger_fg))
                background = GradientDrawable().apply {
                    setColor(getColor(R.color.tone_danger_bg))
                    cornerRadius = UiKit.dpInt(this@SaveSyncSettingsActivity, 14).toFloat()
                }
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply { topMargin = UiKit.dpInt(this@SaveSyncSettingsActivity, 10) }
            }
            actionsCard.addView(btnClear)
        }

        val statusView = TextView(this).apply {
            textSize = 12.5f
            setTextColor(getColor(R.color.ui_text_secondary))
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = UiKit.dpInt(this@SaveSyncSettingsActivity, 10) }
        }
        actionsCard.addView(statusView)
        root.addView(actionsCard)

        fun currentDraftConfig(): WebDavConfig = WebDavConfig(
            enabled = switchEnable.isChecked,
            autoSync = switchAuto.isChecked,
            serverUrl = urlInput.text?.toString().orEmpty().trim(),
            username = userInput?.text?.toString().orEmpty().trim(),
            password = passInput?.text?.toString().orEmpty(),
            remotePath = remotePathInput.text?.toString().orEmpty().trim()
                .ifBlank { WebDavConfig.DEFAULT_REMOTE_PATH },
            lastSyncTimeMs = if (sameProtocol) saved.lastSyncTimeMs else 0L,
            syncAllGames = syncAllGames,
            selectedGames = if (syncAllGames) emptySet() else LinkedHashSet(selectedGames),
            protocol = proto,
            smbDomain = smbDomainInput?.text?.toString().orEmpty().trim(),
            sshPrivateKey = sshKeyInput?.text?.toString().orEmpty().trim(),
            tlsInsecure = switchTlsInsecure?.isChecked ?: false
        )

        fun setBusy(busy: Boolean) {
            btnTest.isEnabled = !busy
            btnSyncNow.isEnabled = !busy
            btnSave.isEnabled = !busy
            btnClear?.isEnabled = !busy
            gamesRow.isEnabled = !busy
            gamesRow.alpha = if (busy) 0.5f else 1f
            urlInput.isEnabled = !busy
            userInput?.isEnabled = !busy
            passInput?.isEnabled = !busy
            smbDomainInput?.isEnabled = !busy
            sshKeyInput?.isEnabled = !busy
            clearSshKeyBtn?.isEnabled = !busy
            switchTlsInsecure?.isEnabled = !busy
            remotePathInput.isEnabled = !busy
            switchEnable.isEnabled = !busy
            switchAuto.isEnabled = !busy
        }

        fun showStatus(text: String, isError: Boolean = false) {
            statusView.text = text
            statusView.setTextColor(
                getColor(if (isError) R.color.tone_danger_fg else R.color.ui_text_secondary)
            )
            statusView.visibility = View.VISIBLE
        }

        gamesRow.setOnClickListener {
            if (!gamesRow.isEnabled) return@setOnClickListener
            scope.launch {
                val keys = withContext(Dispatchers.IO) {
                    WebDavSaveSync.availableGameKeys(applicationContext, selectedGames)
                }
                if (isFinishing || isDestroyed || editingProtocol != proto) return@launch
                if (keys.isEmpty()) {
                    showStatus(getString(R.string.webdav_no_games_available))
                    return@launch
                }
                val labels = keys.toTypedArray<CharSequence>()
                val checked = BooleanArray(keys.size) { idx ->
                    syncAllGames || selectedGames.contains(keys[idx])
                }
                val picker = AlertDialog.Builder(this@SaveSyncSettingsActivity)
                    .setTitle(R.string.webdav_select_games_title)
                    .setMultiChoiceItems(labels, checked) { _, which, isChecked ->
                        checked[which] = isChecked
                    }
                    .setNeutralButton(R.string.webdav_games_all) { _, _ ->
                        syncAllGames = true
                        selectedGames.clear()
                        refreshGamesValue()
                    }
                    .setNegativeButton(R.string.cancel, null)
                    .setPositiveButton(android.R.string.ok) { _, _ ->
                        val picked = LinkedHashSet<String>()
                        for (i in keys.indices) {
                            if (checked[i]) picked.add(keys[i])
                        }
                        if (picked.size == keys.size) {
                            syncAllGames = true
                            selectedGames.clear()
                        } else {
                            syncAllGames = false
                            selectedGames = picked
                        }
                        refreshGamesValue()
                    }
                    .create()
                picker.show()
                UiKit.tintAlertDialog(picker, accent)
                trackDialog(picker)
            }
        }

        btnTest.setOnClickListener {
            val draft = currentDraftConfig()
            if (!draft.isConfigured) {
                showStatus(getString(R.string.webdav_error_missing_url), isError = true)
                return@setOnClickListener
            }
            setBusy(true)
            showStatus(getString(R.string.webdav_testing))
            activeJob = scope.launch {
                val err = withContext(Dispatchers.IO) {
                    try {
                        WebDavSaveSync.testConnection(draft)
                        null
                    } catch (t: Throwable) {
                        t.message ?: t.javaClass.simpleName
                    }
                }
                if (isFinishing || isDestroyed || editingProtocol != proto) return@launch
                setBusy(false)
                if (err == null) {
                    showStatus(getString(R.string.webdav_test_ok))
                } else {
                    showStatus(getString(R.string.webdav_test_failed, err), isError = true)
                }
            }
        }

        btnSyncNow.setOnClickListener {
            val draft = currentDraftConfig()
            if (!draft.isConfigured) {
                showStatus(getString(R.string.webdav_error_missing_url), isError = true)
                return@setOnClickListener
            }
            if (!draft.syncAllGames && draft.selectedGames.isEmpty()) {
                showStatus(getString(R.string.webdav_error_no_games_selected), isError = true)
                return@setOnClickListener
            }
            if (GameCatalog.isGameProcessRunning(this)) {
                showStatus(getString(R.string.webdav_error_game_running), isError = true)
                return@setOnClickListener
            }
            WebDavSaveSync.saveConfig(this, draft)
            setBusy(true)
            showStatus(getString(R.string.webdav_syncing))
            val cancelHandle = WebDavCancelHandle()
            activeCancel = cancelHandle
            activeJob = scope.launch {
                val result = withContext(Dispatchers.IO) {
                    try {
                        Result.success(
                            WebDavSaveSync.syncAll(
                                context = applicationContext,
                                mode = WebDavSaveSync.Mode.TWO_WAY,
                                configOverride = draft,
                                cancelHandle = cancelHandle
                            )
                        )
                    } catch (t: Throwable) {
                        Result.failure(t)
                    }
                }
                if (activeCancel === cancelHandle) activeCancel = null
                if (isFinishing || isDestroyed || editingProtocol != proto) return@launch
                setBusy(false)
                result.fold(
                    onSuccess = { summary ->
                        showStatus(WebDavSettingsDialog.formatSummary(this@SaveSyncSettingsActivity, summary))
                    },
                    onFailure = { err ->
                        showStatus(
                            getString(R.string.webdav_sync_failed, err.message ?: err.javaClass.simpleName),
                            isError = true
                        )
                    }
                )
            }
        }

        btnSave.setOnClickListener {
            val draft = currentDraftConfig()
            if (draft.enabled && !draft.isConfigured) {
                showStatus(getString(R.string.webdav_error_missing_url), isError = true)
                return@setOnClickListener
            }
            if (!draft.isConfigured) {
                WebDavSaveSync.clearConfig(this)
            } else {
                WebDavSaveSync.saveConfig(this, draft)
            }
            editingProtocol = null
            renderCurrentLevel(TransitionDir.BACKWARD)
        }

        btnClear?.setOnClickListener {
            cancelActiveWork()
            WebDavSaveSync.clearConfig(this)
            editingProtocol = null
            renderCurrentLevel(TransitionDir.BACKWARD)
        }

        return ScrollView(this).apply {
            isFillViewport = true
            addView(root)
        }
    }
}
