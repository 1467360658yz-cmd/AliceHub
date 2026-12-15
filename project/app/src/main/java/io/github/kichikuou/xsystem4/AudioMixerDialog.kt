package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.graphics.Color
import android.view.Gravity
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView

object AudioMixerDialog {

    private data class ChannelSpec(
        val label: String,
        val muteFlag: Int,
        val maxPct: Int,
        val getPct: () -> Int,
        val setPct: (Int) -> Unit
    )

    fun show(
        activity: Activity,
        accentColor: Int,
        initialConfig: GameModifierBridge.AudioMixerConfig,
        hasVoice: Boolean,
        isLiveSession: Boolean,
        dialogBuilder: () -> AlertDialog.Builder,
        onLivePreview: ((GameModifierBridge.AudioMixerConfig) -> Unit)? = null,
        onSave: (GameModifierBridge.AudioMixerConfig, Boolean) -> Unit
    ) {
        val lang = AppSettings.resolveLocale(activity).language
        val isZh = lang.startsWith("zh")
        val isJa = lang.startsWith("ja")
        fun tr(zh: String, ja: String, en: String): String = when {
            isZh -> zh
            isJa -> ja
            else -> en
        }

        val uiCtx = AppSettings.wrapDialogContext(activity)
        val density = uiCtx.resources.displayMetrics.density
        fun dp(v: Int): Int = (v * density).toInt()

        val initial = initialConfig.clamped()
        var current = initial
        var lastPreviewed = initial
        var confirmed = false
        var syncingViews = false

        fun previewIfLive(cfg: GameModifierBridge.AudioMixerConfig) {
            if (onLivePreview != null && cfg != lastPreviewed) {
                lastPreviewed = cfg
                onLivePreview(cfg)
            }
        }

        val channels = buildList {
            add(
                ChannelSpec(
                    label = tr("主音量", "マスター音量", "Master"),
                    muteFlag = GameModifierBridge.AUDIO_MIXER_MUTE_MASTER,
                    maxPct = GameModifierBridge.AUDIO_MIXER_MASTER_MAX,
                    getPct = { current.masterPct },
                    setPct = { v -> current = current.copy(masterPct = v).clamped() }
                )
            )
            add(
                ChannelSpec(
                    label = tr("背景音乐 (BGM)", "BGM", "BGM"),
                    muteFlag = GameModifierBridge.AUDIO_MIXER_MUTE_BGM,
                    maxPct = GameModifierBridge.AUDIO_MIXER_CH_MAX,
                    getPct = { current.bgmPct },
                    setPct = { v -> current = current.copy(bgmPct = v).clamped() }
                )
            )
            add(
                ChannelSpec(
                    label = if (hasVoice) {
                        tr("音效 (SE)", "効果音 (SE)", "SE")
                    } else {
                        tr("音效与语音", "効果音・音声", "SE & Voice")
                    },
                    muteFlag = GameModifierBridge.AUDIO_MIXER_MUTE_SE,
                    maxPct = GameModifierBridge.AUDIO_MIXER_CH_MAX,
                    getPct = { current.sePct },
                    setPct = { v -> current = current.copy(sePct = v).clamped() }
                )
            )
            if (hasVoice) {
                add(
                    ChannelSpec(
                        label = tr("角色语音", "キャラクター音声", "Voice"),
                        muteFlag = GameModifierBridge.AUDIO_MIXER_MUTE_VOICE,
                        maxPct = GameModifierBridge.AUDIO_MIXER_CH_MAX,
                        getPct = { current.voicePct },
                        setPct = { v -> current = current.copy(voicePct = v).clamped() }
                    )
                )
            }
        }

        val scroll = ScrollView(uiCtx)
        val container = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(22), dp(6), dp(22), dp(8))
            clipToPadding = false
        }

        val descTv = TextView(uiCtx).apply {
            text = if (isLiveSession) {
                tr(
                    "仅对当前游戏生效 · 拖动滑块或切换静音实时生效，不修改游戏自带音量设置",
                    "このゲームのみ適用 · スライダーや消音はリアルタイム反映（ゲーム設定は変更しません）",
                    "Per-game live mixer · Changes apply immediately without altering in-game settings"
                )
            } else {
                tr(
                    "仅对当前游戏生效 · 下次启动或回到游戏时自动应用，不修改游戏自带音量设置",
                    "このゲームのみ適用 · 次回起動・復帰時に自動反映（ゲーム設定は変更しません）",
                    "Per-game audio mixer · Applied automatically on game launch without altering in-game settings"
                )
            }
            setTextAppearance(R.style.TextAppearance_Launcher_Caption)
            textSize = 13f
            setLineSpacing(dp(2).toFloat(), 1f)
            setPadding(0, 0, 0, dp(12))
        }
        container.addView(descTv)

        val mutedColor = Color.parseColor("#C62828")
        val quantum = 5
        val rowRefreshers = mutableListOf<() -> Unit>()

        for ((idx, ch) in channels.withIndex()) {
            val rowWrap = LinearLayout(uiCtx).apply {
                orientation = LinearLayout.VERTICAL
                background = UiKit.accentCard(uiCtx, accentColor, R.dimen.ui_radius_card, clickable = false)
                setPadding(dp(14), dp(10), dp(14), dp(8))
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    if (idx > 0) topMargin = dp(10)
                }
            }

            val topRow = LinearLayout(uiCtx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                )
            }

            val nameTv = TextView(uiCtx).apply {
                text = ch.label
                setTextAppearance(R.style.TextAppearance_Launcher_CardTitle)
                textSize = 14f
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
            }

            val pctTv = TextView(uiCtx).apply {
                setTextAppearance(R.style.TextAppearance_Launcher_Caption)
                textSize = 13f
                setPadding(dp(8), 0, dp(10), 0)
            }

            val muteBtn = Button(uiCtx, null, 0, R.style.Widget_Launcher_Button_Small).apply {
                minWidth = dp(64)
                minimumWidth = dp(64)
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                )
            }

            val seekBar = SeekBar(uiCtx).apply {
                max = ch.maxPct / quantum
                UiKit.tintSeekBar(this, accentColor)
                setPadding(dp(6), dp(10), dp(6), dp(6))
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    marginStart = -dp(6)
                    marginEnd = -dp(6)
                }
            }

            fun refreshRow(syncBar: Boolean) {
                val pct = ch.getPct()
                val muted = current.isMuted(ch.muteFlag)
                pctTv.text = if (muted) {
                    tr("已静音", "消音", "Muted")
                } else {
                    "$pct%"
                }
                muteBtn.text = if (muted) {
                    tr("已静音", "消音中", "Muted")
                } else {
                    tr("静音", "消音", "Mute")
                }
                if (muted) {
                    UiKit.styleFilledAccentButton(muteBtn, mutedColor)
                } else {
                    UiKit.styleTonalAccentButton(muteBtn, accentColor)
                }
                seekBar.alpha = if (muted) 0.45f else 1.0f
                if (syncBar) {
                    syncingViews = true
                    seekBar.progress = (pct / quantum).coerceIn(0, seekBar.max)
                    syncingViews = false
                }
            }

            muteBtn.setOnClickListener {
                val nextMask = current.muteMask xor ch.muteFlag
                current = current.copy(muteMask = nextMask).clamped()
                refreshRow(syncBar = false)
                previewIfLive(current)
            }

            seekBar.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(bar: SeekBar?, progress: Int, fromUser: Boolean) {
                    if (syncingViews || !fromUser) return
                    val pct = (progress * quantum).coerceIn(0, ch.maxPct)
                    ch.setPct(pct)
                    // Unmute the channel automatically when the user drags its slider up from muted state
                    if (pct > 0 && current.isMuted(ch.muteFlag)) {
                        current = current.copy(muteMask = current.muteMask and ch.muteFlag.inv()).clamped()
                    }
                    refreshRow(syncBar = false)
                    previewIfLive(current)
                }

                override fun onStartTrackingTouch(bar: SeekBar?) {}
                override fun onStopTrackingTouch(bar: SeekBar?) {
                    previewIfLive(current)
                }
            })

            rowRefreshers.add { refreshRow(syncBar = true) }

            topRow.addView(nameTv)
            topRow.addView(pctTv)
            topRow.addView(muteBtn)
            rowWrap.addView(topRow)
            rowWrap.addView(seekBar)
            container.addView(rowWrap)
        }

        rowRefreshers.forEach { it() }
        scroll.addView(container)

        val dlg = dialogBuilder()
            .setTitle(tr("独立混音器", "オーディオミキサー", "Audio Mixer"))
            .setView(scroll)
            .setPositiveButton(R.string.ok) { _, _ ->
                confirmed = true
                lastPreviewed = current
                onSave(current, false)
            }
            .setNeutralButton(tr("恢复默认", "標準に戻す", "Reset")) { _, _ ->
                confirmed = true
                val resetCfg = GameModifierBridge.AudioMixerConfig()
                current = resetCfg
                lastPreviewed = resetCfg
                onSave(resetCfg, true)
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
        dlg.setOnDismissListener {
            if (!confirmed && lastPreviewed != initial) {
                lastPreviewed = initial
                onLivePreview?.invoke(initial)
            }
        }
    }
}
