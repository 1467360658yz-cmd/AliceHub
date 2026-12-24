package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.app.Application
import android.app.Dialog
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.text.InputType
import android.text.TextUtils
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.EditText
import android.widget.ImageView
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

        var selectedProtocol = initial.protocol

        // 5-protocol picker card (SMB / SFTP / WebDAV / FTP / NFS)
        root.addView(TextView(activity).apply {
            setText(R.string.sync_protocols_section)
            textSize = 12f
            setTextColor(activity.getColor(R.color.ui_text_secondary))
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = UiKit.dpInt(activity, 6) }
        })

        val protocolCard = LinearLayout(activity).apply {
            id = R.id.sync_protocol_picker
            orientation = LinearLayout.VERTICAL
            background = GradientDrawable().apply {
                setColor(activity.getColor(R.color.ui_surface))
                cornerRadius = UiKit.dpInt(activity, 14).toFloat()
                setStroke(UiKit.dpInt(activity, 1), activity.getColor(R.color.ui_divider))
            }
            clipToOutline = true
        }
        val protocolRows = LinkedHashMap<SyncProtocol, Pair<LinearLayout, TextView>>()
        fun protocolColor(p: SyncProtocol): Int = when (p) {
            SyncProtocol.SMB -> Color.parseColor("#1976D2")
            SyncProtocol.SFTP -> Color.parseColor("#2E7D32")
            SyncProtocol.WEBDAV -> Color.parseColor("#F57C00")
            SyncProtocol.FTP -> Color.parseColor("#8E24AA")
            SyncProtocol.NFS -> Color.parseColor("#0097A7")
        }
        fun protocolBadgeText(p: SyncProtocol): String = when (p) {
            SyncProtocol.SMB -> "SMB"
            SyncProtocol.SFTP -> "SSH"
            SyncProtocol.WEBDAV -> "DAV"
            SyncProtocol.FTP -> "FTP"
            SyncProtocol.NFS -> "NFS"
        }
        fun protocolDescRes(p: SyncProtocol): Int = when (p) {
            SyncProtocol.SMB -> R.string.sync_proto_smb_desc
            SyncProtocol.SFTP -> R.string.sync_proto_sftp_desc
            SyncProtocol.WEBDAV -> R.string.sync_proto_webdav_desc
            SyncProtocol.FTP -> R.string.sync_proto_ftp_desc
            SyncProtocol.NFS -> R.string.sync_proto_nfs_desc
        }

        lateinit var applyProtocolSelection: (SyncProtocol) -> Unit

        SyncProtocol.UI_ORDER.forEachIndexed { idx, proto ->
            if (idx > 0) {
                protocolCard.addView(View(activity).apply {
                    setBackgroundColor(activity.getColor(R.color.ui_divider))
                    layoutParams = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 1).apply {
                        marginStart = UiKit.dpInt(activity, 54)
                    }
                })
            }
            val row = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(
                    UiKit.dpInt(activity, 12),
                    UiKit.dpInt(activity, 9),
                    UiKit.dpInt(activity, 12),
                    UiKit.dpInt(activity, 9)
                )
                isClickable = true
                isFocusable = true
            }
            val badge = TextView(activity).apply {
                text = protocolBadgeText(proto)
                textSize = 10f
                typeface = Typeface.DEFAULT_BOLD
                setTextColor(Color.WHITE)
                gravity = Gravity.CENTER
                background = GradientDrawable().apply {
                    setColor(protocolColor(proto))
                    cornerRadius = UiKit.dpInt(activity, 9).toFloat()
                }
                layoutParams = LinearLayout.LayoutParams(
                    UiKit.dpInt(activity, 34),
                    UiKit.dpInt(activity, 34)
                ).apply { marginEnd = UiKit.dpInt(activity, 10) }
            }
            val col = LinearLayout(activity).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                    marginEnd = UiKit.dpInt(activity, 8)
                }
            }
            col.addView(TextView(activity).apply {
                text = proto.displayName
                textSize = 14f
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                setTextColor(activity.getColor(R.color.ui_text_primary))
            })
            col.addView(TextView(activity).apply {
                setText(protocolDescRes(proto))
                textSize = 11.5f
                setTextColor(activity.getColor(R.color.ui_text_secondary))
                maxLines = 2
                ellipsize = TextUtils.TruncateAt.END
            })
            val check = TextView(activity).apply {
                text = "✓"
                textSize = 15f
                typeface = Typeface.DEFAULT_BOLD
                setTextColor(UiKit.accentOnSurface(activity, accent))
                visibility = View.INVISIBLE
            }
            row.addView(badge)
            row.addView(col)
            row.addView(check)
            row.setOnClickListener {
                if (row.isEnabled) applyProtocolSelection(proto)
            }
            protocolRows[proto] = Pair(row, check)
            protocolCard.addView(row)
        }
        root.addView(protocolCard)

        root.addView(TextView(activity).apply {
            setText(R.string.sync_proto_hint_smb)
            textSize = 11.5f
            setTextColor(activity.getColor(R.color.ui_text_secondary))
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = UiKit.dpInt(activity, 6)
                bottomMargin = UiKit.dpInt(activity, 8)
            }
        })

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

        var syncAllGames = initial.syncAllGames
        var selectedGames = LinkedHashSet(initial.selectedGames)

        val gamesValueView = TextView(activity).apply {
            textSize = 13.5f
            setTextColor(activity.getColor(R.color.ui_text_secondary))
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { marginEnd = UiKit.dpInt(activity, 4) }
        }
        fun refreshGamesValue() {
            gamesValueView.text = if (syncAllGames) {
                activity.getString(R.string.webdav_games_all)
            } else {
                activity.getString(R.string.webdav_games_selected, selectedGames.size)
            }
        }
        refreshGamesValue()

        val gamesRow = LinearLayout(activity).apply {
            id = R.id.row_webdav_games
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = UiKit.dpInt(activity, 44)
            setPadding(0, UiKit.dpInt(activity, 6), 0, UiKit.dpInt(activity, 6))
            setBackgroundResource(R.drawable.bg_row_action)
            isClickable = true
            isFocusable = true
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = UiKit.dpInt(activity, 2) }
        }
        gamesRow.addView(TextView(activity).apply {
            setText(R.string.webdav_sync_games)
            textSize = 14.5f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            setTextColor(activity.getColor(R.color.ui_text_primary))
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginEnd = UiKit.dpInt(activity, 8)
            }
        })
        gamesRow.addView(gamesValueView)
        gamesRow.addView(ImageView(activity).apply {
            setImageResource(R.drawable.ic_chevron_right)
            imageTintList = android.content.res.ColorStateList.valueOf(activity.getColor(R.color.ui_text_tertiary))
            layoutParams = LinearLayout.LayoutParams(UiKit.dpInt(activity, 18), UiKit.dpInt(activity, 18))
        })
        root.addView(gamesRow)

        root.addView(makeFieldLabel(R.string.webdav_server_url))
        val urlInput = makeInput(
            R.string.webdav_server_url_hint,
            initial.serverUrl,
            InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
        )
        root.addView(urlInput)

        val userLabel = makeFieldLabel(R.string.webdav_username)
        root.addView(userLabel)
        val userInput = makeInput(
            R.string.webdav_username_hint,
            initial.username,
            InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
        )
        root.addView(userInput)

        val passLabel = makeFieldLabel(R.string.webdav_password)
        root.addView(passLabel)
        val passRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val passInput = EditText(activity).apply {
            setHint(R.string.webdav_password_hint)
            setText(initial.password)
            isSingleLine = true
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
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

        val smbDomainLabel = makeFieldLabel(R.string.sync_smb_domain)
        val smbDomainInput = makeInput(
            R.string.sync_smb_domain_hint,
            initial.smbDomain,
            InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
        )
        root.addView(smbDomainLabel)
        root.addView(smbDomainInput)

        val sshKeyHeader = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = gap }
        }
        sshKeyHeader.addView(TextView(activity).apply {
            setText(R.string.sync_ssh_key)
            textSize = 12f
            setTextColor(activity.getColor(R.color.ui_text_secondary))
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        })
        val sshKeyInput = EditText(activity).apply {
            setHint(R.string.sync_ssh_key_hint)
            setText(initial.sshPrivateKey)
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            minLines = 2
            maxLines = 4
            textSize = 12f
            typeface = Typeface.MONOSPACE
            setTextColor(activity.getColor(R.color.ui_text_primary))
            setHintTextColor(activity.getColor(R.color.ui_text_tertiary))
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        }
        val clearSshKeyBtn = TextView(activity).apply {
            setText(R.string.sync_ssh_key_clear)
            textSize = 12f
            setTextColor(UiKit.accentOnSurface(activity, accent))
            setPadding(UiKit.dpInt(activity, 8), UiKit.dpInt(activity, 4), 0, UiKit.dpInt(activity, 4))
            setOnClickListener { sshKeyInput.setText("") }
        }
        sshKeyHeader.addView(clearSshKeyBtn)
        root.addView(sshKeyHeader)
        root.addView(sshKeyInput)

        val (tlsInsecureRow, switchTlsInsecure) = makeSwitchRow(
            R.string.sync_tls_insecure,
            R.string.sync_tls_insecure_desc,
            initial.tlsInsecure
        )
        root.addView(tlsInsecureRow)

        root.addView(makeFieldLabel(R.string.webdav_remote_path))
        val remotePathInput = makeInput(
            R.string.webdav_remote_path_hint,
            initial.remotePath.ifBlank { WebDavConfig.DEFAULT_REMOTE_PATH },
            InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
        )
        root.addView(remotePathInput)

        val selectedBg = Color.argb(
            26,
            Color.red(accent),
            Color.green(accent),
            Color.blue(accent)
        )
        applyProtocolSelection = { proto ->
            selectedProtocol = proto
            for ((p, pair) in protocolRows) {
                val (row, check) = pair
                val isSel = (p == proto)
                row.setBackgroundColor(if (isSel) selectedBg else Color.TRANSPARENT)
                check.visibility = if (isSel) View.VISIBLE else View.INVISIBLE
            }
            urlInput.setHint(
                when (proto) {
                    SyncProtocol.SMB -> R.string.sync_url_hint_smb
                    SyncProtocol.SFTP -> R.string.sync_url_hint_sftp
                    SyncProtocol.WEBDAV -> R.string.webdav_server_url_hint
                    SyncProtocol.FTP -> R.string.sync_url_hint_ftp
                    SyncProtocol.NFS -> R.string.sync_url_hint_nfs
                }
            )
            val authVis = if (proto.supportsAuth) View.VISIBLE else View.GONE
            userLabel.visibility = authVis
            userInput.visibility = authVis
            passLabel.visibility = authVis
            passRow.visibility = authVis
            passInput.setHint(
                if (proto == SyncProtocol.SFTP) R.string.sync_password_hint_sftp else R.string.webdav_password_hint
            )
            val smbVis = if (proto.supportsSmbDomain) View.VISIBLE else View.GONE
            smbDomainLabel.visibility = smbVis
            smbDomainInput.visibility = smbVis
            val sshVis = if (proto.supportsSshKey) View.VISIBLE else View.GONE
            sshKeyHeader.visibility = sshVis
            sshKeyInput.visibility = sshVis
            tlsInsecureRow.visibility = if (proto.supportsTlsInsecure) View.VISIBLE else View.GONE
        }
        applyProtocolSelection(selectedProtocol)

        // Compact action buttons row (Test + Sync Now)
        val actionRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = UiKit.dpInt(activity, 16) }
        }
        val btnPadH = UiKit.dpInt(activity, 12)
        val btnPadV = UiKit.dpInt(activity, 10)
        val btnMinH = UiKit.dpInt(activity, 42)
        val btnTest = Button(activity, null, 0).apply {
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
                marginEnd = UiKit.dpInt(activity, 10)
            }
        }
        val btnSyncNow = Button(activity, null, 0).apply {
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
            lastSyncTimeMs = initial.lastSyncTimeMs,
            syncAllGames = syncAllGames,
            selectedGames = if (syncAllGames) emptySet() else LinkedHashSet(selectedGames),
            protocol = selectedProtocol,
            smbDomain = smbDomainInput.text?.toString().orEmpty().trim(),
            sshPrivateKey = sshKeyInput.text?.toString().orEmpty().trim(),
            tlsInsecure = switchTlsInsecure.isChecked
        )

        var activeJob: Job? = null
        var activeCancel: WebDavCancelHandle? = null
        fun setBusy(busy: Boolean) {
            btnTest.isEnabled = !busy
            btnSyncNow.isEnabled = !busy
            gamesRow.isEnabled = !busy
            gamesRow.alpha = if (busy) 0.5f else 1f
            for ((_, pair) in protocolRows) {
                pair.first.isEnabled = !busy
                pair.first.alpha = if (busy) 0.5f else 1f
            }
            urlInput.isEnabled = !busy
            userInput.isEnabled = !busy
            passInput.isEnabled = !busy
            smbDomainInput.isEnabled = !busy
            sshKeyInput.isEnabled = !busy
            clearSshKeyBtn.isEnabled = !busy
            switchTlsInsecure.isEnabled = !busy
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
            activeCancel?.cancel()
            activeCancel = null
            activeJob?.cancel()
            activeJob = null
        }

        gamesRow.setOnClickListener {
            if (!gamesRow.isEnabled) return@setOnClickListener
            scope.launch {
                val keys = withContext(Dispatchers.IO) {
                    WebDavSaveSync.availableGameKeys(activity.applicationContext, selectedGames)
                }
                if (activity.isFinishing || activity.isDestroyed || !dlg.isShowing) return@launch
                if (keys.isEmpty()) {
                    showStatus(activity.getString(R.string.webdav_no_games_available))
                    return@launch
                }
                val labels = keys.toTypedArray<CharSequence>()
                val checked = BooleanArray(keys.size) { idx ->
                    syncAllGames || selectedGames.contains(keys[idx])
                }
                val picker = AlertDialog.Builder(activity)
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
                onTrackDialog(picker)
            }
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
            if (!draft.syncAllGames && draft.selectedGames.isEmpty()) {
                showStatus(activity.getString(R.string.webdav_error_no_games_selected), isError = true)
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
            val cancelHandle = WebDavCancelHandle()
            activeCancel = cancelHandle
            activeJob = scope.launch {
                val result = withContext(Dispatchers.IO) {
                    try {
                        Result.success(
                            WebDavSaveSync.syncAll(
                                context = activity.applicationContext,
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
        val config = WebDavSaveSync.loadConfigSummary(activity)
        if (!config.isAutoSyncActive || !config.shouldSyncGame(saveDir.name)) {
            if (!activity.isFinishing && !activity.isDestroyed) {
                onReady()
            }
            return
        }
        if (activity.isFinishing || activity.isDestroyed) {
            return
        }
        val cancelHandle = WebDavCancelHandle()
        var launched = false
        var lifecycleCallbacks: Application.ActivityLifecycleCallbacks? = null
        val app = activity.application

        fun unregisterLifecycle() {
            val cb = lifecycleCallbacks ?: return
            lifecycleCallbacks = null
            try {
                app?.unregisterActivityLifecycleCallbacks(cb)
            } catch (_: Throwable) {
            }
        }

        fun proceed() {
            if (launched) return
            launched = true
            unregisterLifecycle()
            if (activity.isFinishing || activity.isDestroyed) return
            onReady()
        }

        val dlg = AlertDialog.Builder(activity)
            .setMessage(R.string.webdav_syncing)
            .setNegativeButton(R.string.webdav_skip_launch_sync) { _, _ ->
                cancelHandle.cancel()
                proceed()
            }
            .setCancelable(true)
            .setOnCancelListener {
                cancelHandle.cancel()
                proceed()
            }
            .create()

        if (app != null) {
            val cb = object : Application.ActivityLifecycleCallbacks {
                override fun onActivityCreated(a: Activity, savedInstanceState: Bundle?) {}
                override fun onActivityStarted(a: Activity) {}
                override fun onActivityResumed(a: Activity) {}
                override fun onActivityPaused(a: Activity) {}
                override fun onActivityStopped(a: Activity) {}
                override fun onActivitySaveInstanceState(a: Activity, outState: Bundle) {}
                override fun onActivityDestroyed(a: Activity) {
                    if (a !== activity) return
                    launched = true
                    cancelHandle.cancel()
                    unregisterLifecycle()
                    try {
                        if (dlg.isShowing) dlg.dismiss()
                    } catch (_: Throwable) {
                    }
                }
            }
            lifecycleCallbacks = cb
            app.registerActivityLifecycleCallbacks(cb)
        }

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
                    cancelHandle = cancelHandle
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
