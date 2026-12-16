package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.text.TextUtils
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.ImageButton
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.Executor
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicInteger

object QuickSaveDialog {

    internal interface Backend {
        fun listQuickSaves(): GameModifierBridge.QuickSaveListResult
        fun quickSave(slot: Int): GameModifierBridge.QuickSaveOpResult
        fun quickLoad(slot: Int): GameModifierBridge.QuickSaveOpResult
        fun quickSaveDelete(slot: Int): GameModifierBridge.QuickSaveOpResult
    }

    private val defaultBackend = object : Backend {
        override fun listQuickSaves() = GameModifierBridge.listQuickSaves()
        override fun quickSave(slot: Int) = GameModifierBridge.quickSave(slot)
        override fun quickLoad(slot: Int) = GameModifierBridge.quickLoad(slot)
        override fun quickSaveDelete(slot: Int) = GameModifierBridge.quickSaveDelete(slot)
    }

    private val worker: Executor = Executors.newSingleThreadExecutor { r ->
        Thread(r, "AliceHubQuickSave").apply { isDaemon = true }
    }

    fun show(
        activity: Activity,
        accentColor: Int,
        dialogBuilder: () -> AlertDialog.Builder,
        onLoaded: (() -> Unit)? = null
    ) {
        showInternal(activity, accentColor, dialogBuilder, onLoaded, defaultBackend, worker)
    }

    @JvmName("showForTest")
    internal fun showForTest(
        activity: Activity,
        accentColor: Int,
        dialogBuilder: () -> AlertDialog.Builder,
        onLoaded: (() -> Unit)?,
        backend: Backend,
        executor: Executor
    ) {
        showInternal(activity, accentColor, dialogBuilder, onLoaded, backend, executor)
    }

    private fun showInternal(
        activity: Activity,
        accentColor: Int,
        dialogBuilder: () -> AlertDialog.Builder,
        onLoaded: (() -> Unit)?,
        backend: Backend,
        executor: Executor
    ) {
        val lang = AppSettings.resolveLocale(activity).language
        val isZh = lang.startsWith("zh")
        val isJa = lang.startsWith("ja")
        fun tr(zh: String, ja: String, en: String): String = when {
            isZh -> zh
            isJa -> ja
            else -> en
        }

        fun formatDesc(slotCount: Int): String {
            val count = if (slotCount > 0) slotCount else GameModifierBridge.DEFAULT_QUICK_SAVE_MAX_SLOTS
            return tr(
                "即时保存或恢复当前进度、画面与背景音乐（$count 个独立槽位，不影响游戏自带存档）",
                "現在の進行・画面・BGMを即座に保存/復元します（${count}個の独立スロット、ゲーム内セーブには影響しません）",
                "Save or restore current progress, visuals, and BGM ($count slots, separate from in-game saves)"
            )
        }

        fun formatError(err: String?): String = when (err) {
            "movie_playing" -> tr("视频播放期间无法即时存档", "動画再生中はクイックセーブできません", "Unavailable during movie playback")
            "ain_mismatch" -> tr("该存档与当前游戏版本不匹配", "現在のゲームとバージョンが一致しません", "Incompatible with current game version")
            "slot_empty" -> tr("该槽位为空", "スロットが空です", "Slot is empty")
            "invalid_slot" -> tr("无效槽位", "無効なスロットです", "Invalid slot")
            "timeout" -> tr("游戏正忙，请稍后重试", "ゲームがビジー状態です。再試行してください", "Game is busy, please try again")
            "busy" -> tr("操作进行中，请稍候", "処理中です", "Operation in progress")
            "unsupported" -> tr("当前引擎暂不支持即时存档", "このエンジンでは未対応です", "Not supported by this engine")
            "no_save_dir" -> tr("未找到存档目录", "セーブフォルダが見つかりません", "Save directory unavailable")
            else -> tr("操作失败（${err ?: "未知错误"}）", "失敗しました (${err ?: "error"})", "Failed (${err ?: "error"})")
        }

        val uiCtx = AppSettings.wrapDialogContext(activity)
        val density = uiCtx.resources.displayMetrics.density
        fun dp(v: Int): Int = (v * density).toInt()
        val timeFmt = SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.getDefault())

        val scroll = ScrollView(uiCtx).apply {
            isSmoothScrollingEnabled = true
            scrollBarStyle = View.SCROLLBARS_OUTSIDE_OVERLAY
        }
        val container = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(6), dp(20), dp(10))
            clipToPadding = false
        }

        val descTv = TextView(uiCtx).apply {
            text = formatDesc(GameModifierBridge.DEFAULT_QUICK_SAVE_MAX_SLOTS)
            setTextAppearance(R.style.TextAppearance_Launcher_Caption)
            textSize = 13f
            setLineSpacing(dp(2).toFloat(), 1f)
            setPadding(0, 0, 0, dp(10))
        }
        container.addView(descTv)

        val statusTv = TextView(uiCtx).apply {
            setTextAppearance(R.style.TextAppearance_Launcher_Caption)
            textSize = 12f
            setPadding(0, 0, 0, dp(8))
            visibility = View.GONE
        }
        container.addView(statusTv)

        val slotsBox = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        }
        container.addView(slotsBox)
        scroll.addView(container)

        val loadedBitmaps = mutableListOf<Bitmap>()
        val reloadGeneration = AtomicInteger(0)
        var dialogRef: AlertDialog? = null
        var confirmDialogRef: AlertDialog? = null
        var busy = false
        var dismissed = false

        fun clearImageViews(view: View) {
            if (view is ImageView) {
                view.setImageDrawable(null)
            }
            if (view is ViewGroup) {
                for (i in 0 until view.childCount) {
                    clearImageViews(view.getChildAt(i))
                }
            }
        }

        fun recycleBitmaps() {
            for (bmp in loadedBitmaps) {
                try {
                    if (!bmp.isRecycled) bmp.recycle()
                } catch (_: Throwable) {
                }
            }
            loadedBitmaps.clear()
        }

        fun clearSlotViewsAndRecycleBitmaps() {
            for (i in 0 until slotsBox.childCount) {
                clearImageViews(slotsBox.getChildAt(i))
            }
            slotsBox.removeAllViews()
            recycleBitmaps()
        }

        fun dismissConfirmDialog() {
            confirmDialogRef?.let {
                try {
                    if (it.isShowing) it.dismiss()
                } catch (_: Throwable) {
                }
            }
            confirmDialogRef = null
        }

        fun setBusy(isBusy: Boolean, statusMessage: String? = null) {
            busy = isBusy
            if (statusMessage != null) {
                statusTv.text = statusMessage
                statusTv.visibility = View.VISIBLE
            } else {
                statusTv.visibility = View.GONE
            }
            for (i in 0 until slotsBox.childCount) {
                slotsBox.getChildAt(i)?.alpha = if (isBusy) 0.6f else 1.0f
            }
        }

        lateinit var reloadSlots: () -> Unit

        fun showDeleteConfirmDialog(slot: Int) {
            dismissConfirmDialog()
            val confirmDlg = dialogBuilder()
                .setTitle(tr("确认删除即时存档", "クイックセーブを削除", "Delete Quick Save"))
                .setMessage(
                    tr(
                        "确定要删除槽位 $slot 的即时存档吗？此操作无法撤销。",
                        "スロット $slot のクイックセーブを削除しますか？この操作は取り消せません。",
                        "Delete quick save in Slot $slot? This cannot be undone."
                    )
                )
                .setNegativeButton(R.string.cancel, null)
                .setPositiveButton(tr("删除", "削除", "Delete")) { _, _ ->
                    if (busy || dismissed || activity.isFinishing || activity.isDestroyed) return@setPositiveButton
                    setBusy(
                        true,
                        tr("正在删除槽位 $slot…", "スロット $slot を削除中…", "Deleting slot $slot…")
                    )
                    executor.execute {
                        val op = backend.quickSaveDelete(slot)
                        activity.runOnUiThread {
                            if (dismissed || activity.isFinishing || activity.isDestroyed) return@runOnUiThread
                            if (op.ok) {
                                Toast.makeText(
                                    activity,
                                    tr("已清空槽位 $slot", "スロット $slot を削除しました", "Deleted Slot $slot"),
                                    Toast.LENGTH_SHORT
                                ).show()
                                reloadSlots()
                            } else {
                                setBusy(false, null)
                                Toast.makeText(activity, formatError(op.error), Toast.LENGTH_SHORT).show()
                            }
                        }
                    }
                }
                .show()
            confirmDlg.getButton(AlertDialog.BUTTON_POSITIVE)?.setTextColor(uiCtx.getColor(R.color.tone_danger_fg))
            confirmDlg.setOnDismissListener {
                if (confirmDialogRef === confirmDlg) {
                    confirmDialogRef = null
                }
            }
            confirmDialogRef = confirmDlg
        }

        reloadSlots = {
            val gen = reloadGeneration.incrementAndGet()
            executor.execute {
                val res = backend.listQuickSaves()
                val thumbs = HashMap<Int, Bitmap>()
                for (slot in res.slots) {
                    val p = slot.thumbnailPath ?: continue
                    val f = File(p)
                    if (f.isFile && f.length() > 0L) {
                        try {
                            BitmapFactory.decodeFile(p)?.let { thumbs[slot.slot] = it }
                        } catch (_: Throwable) {
                        }
                    }
                }
                activity.runOnUiThread {
                    if (dismissed || gen != reloadGeneration.get() || activity.isFinishing || activity.isDestroyed) {
                        thumbs.values.forEach {
                            try {
                                if (!it.isRecycled) it.recycle()
                            } catch (_: Throwable) {
                            }
                        }
                        return@runOnUiThread
                    }
                    clearSlotViewsAndRecycleBitmaps()
                    loadedBitmaps.addAll(thumbs.values)
                    setBusy(false, null)

                    if (!res.supported) {
                        val tv = TextView(uiCtx).apply {
                            text = formatError("unsupported")
                            setTextAppearance(R.style.TextAppearance_Launcher_Caption)
                            setPadding(0, dp(12), 0, dp(12))
                        }
                        slotsBox.addView(tv)
                        return@runOnUiThread
                    }

                    val slotCount = if (res.maxSlots > 0) res.maxSlots else res.slots.size
                    if (slotCount > 0) {
                        descTv.text = formatDesc(slotCount)
                    }

                    val warnColor = Color.parseColor("#D84315")
                    val thumbPlaceholderColor = if (UiKit.isNight(uiCtx)) 0xFF1F2229.toInt() else 0xFFE6E9F0.toInt()
                    fun makeThumbBg(): GradientDrawable = GradientDrawable().apply {
                        setColor(thumbPlaceholderColor)
                        cornerRadius = dp(8).toFloat()
                    }

                    for ((idx, slotInfo) in res.slots.withIndex()) {
                        val card = LinearLayout(uiCtx).apply {
                            orientation = LinearLayout.HORIZONTAL
                            gravity = Gravity.CENTER_VERTICAL
                            background = UiKit.accentCard(uiCtx, accentColor, R.dimen.ui_radius_card, clickable = false)
                            setPadding(dp(10), dp(10), dp(10), dp(10))
                            layoutParams = LinearLayout.LayoutParams(
                                ViewGroup.LayoutParams.MATCH_PARENT,
                                ViewGroup.LayoutParams.WRAP_CONTENT
                            ).apply {
                                if (idx > 0) topMargin = dp(10)
                            }
                        }

                        val thumbBmp = thumbs[slotInfo.slot]
                        val thumbView: View = if (thumbBmp != null) {
                            ImageView(uiCtx).apply {
                                setImageBitmap(thumbBmp)
                                scaleType = ImageView.ScaleType.CENTER_CROP
                                background = makeThumbBg()
                                clipToOutline = true
                                layoutParams = LinearLayout.LayoutParams(dp(104), dp(62))
                            }
                        } else {
                            TextView(uiCtx).apply {
                                text = if (slotInfo.exists) {
                                    "#${slotInfo.slot}"
                                } else {
                                    tr("空", "空", "Empty")
                                }
                                gravity = Gravity.CENTER
                                setTextAppearance(R.style.TextAppearance_Launcher_Caption)
                                textSize = 12f
                                background = makeThumbBg()
                                layoutParams = LinearLayout.LayoutParams(dp(104), dp(62))
                            }
                        }

                        val rightCol = LinearLayout(uiCtx).apply {
                            orientation = LinearLayout.VERTICAL
                            layoutParams = LinearLayout.LayoutParams(
                                0,
                                ViewGroup.LayoutParams.WRAP_CONTENT,
                                1f
                            ).apply {
                                marginStart = dp(12)
                            }
                        }

                        val titleTv = TextView(uiCtx).apply {
                            text = tr("槽位 ${slotInfo.slot}", "スロット ${slotInfo.slot}", "Slot ${slotInfo.slot}")
                            setTextAppearance(R.style.TextAppearance_Launcher_CardTitle)
                            textSize = 14f
                            maxLines = 1
                            ellipsize = TextUtils.TruncateAt.END
                        }

                        val metaTv = TextView(uiCtx).apply {
                            setTextAppearance(R.style.TextAppearance_Launcher_Caption)
                            textSize = 12f
                            maxLines = 1
                            ellipsize = TextUtils.TruncateAt.END
                            text = when {
                                !slotInfo.exists -> tr("尚未保存", "空きスロット", "Empty slot")
                                !slotInfo.compatible -> tr("版本不匹配（不可读取）", "バージョン不一致", "Incompatible version")
                                slotInfo.timestampMs > 0L -> timeFmt.format(Date(slotInfo.timestampMs))
                                else -> tr("已保存", "保存済み", "Saved")
                            }
                            if (slotInfo.exists && !slotInfo.compatible) {
                                setTextColor(warnColor)
                            }
                            setPadding(0, dp(2), 0, dp(6))
                        }

                        val btnRow = LinearLayout(uiCtx).apply {
                            orientation = LinearLayout.HORIZONTAL
                            gravity = Gravity.CENTER_VERTICAL
                            layoutParams = LinearLayout.LayoutParams(
                                ViewGroup.LayoutParams.MATCH_PARENT,
                                ViewGroup.LayoutParams.WRAP_CONTENT
                            )
                        }

                        val saveBtn = Button(uiCtx, null, 0, R.style.Widget_Launcher_Button_Small).apply {
                            text = tr("保存", "保存", "Save")
                            UiKit.styleFilledAccentButton(this, accentColor)
                            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
                            setOnClickListener {
                                if (busy) return@setOnClickListener
                                setBusy(true, tr("正在保存到槽位 ${slotInfo.slot}…", "スロット ${slotInfo.slot} に保存中…", "Saving slot ${slotInfo.slot}…"))
                                executor.execute {
                                    val op = backend.quickSave(slotInfo.slot)
                                    activity.runOnUiThread saveUi@{
                                        if (dismissed || activity.isFinishing || activity.isDestroyed) return@saveUi
                                        if (op.ok) {
                                            Toast.makeText(
                                                activity,
                                                tr("已保存到槽位 ${slotInfo.slot}", "スロット ${slotInfo.slot} に保存しました", "Saved to Slot ${slotInfo.slot}"),
                                                Toast.LENGTH_SHORT
                                            ).show()
                                            reloadSlots()
                                        } else {
                                            setBusy(false, null)
                                            Toast.makeText(activity, formatError(op.error), Toast.LENGTH_SHORT).show()
                                        }
                                    }
                                }
                            }
                        }

                        val loadBtn = Button(uiCtx, null, 0, R.style.Widget_Launcher_Button_Small).apply {
                            text = tr("读取", "読込", "Load")
                            val canLoad = slotInfo.exists && slotInfo.compatible
                            isEnabled = canLoad
                            alpha = if (canLoad) 1.0f else 0.45f
                            UiKit.styleTonalAccentButton(this, accentColor)
                            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                                marginStart = dp(6)
                            }
                            setOnClickListener {
                                if (busy || !canLoad) return@setOnClickListener
                                setBusy(true, tr("正在读取槽位 ${slotInfo.slot}…", "スロット ${slotInfo.slot} を読込中…", "Loading slot ${slotInfo.slot}…"))
                                executor.execute {
                                    val op = backend.quickLoad(slotInfo.slot)
                                    activity.runOnUiThread loadUi@{
                                        if (dismissed || activity.isFinishing || activity.isDestroyed) return@loadUi
                                        if (op.ok) {
                                            Toast.makeText(
                                                activity,
                                                tr("已读取槽位 ${slotInfo.slot}", "スロット ${slotInfo.slot} を復元しました", "Loaded Slot ${slotInfo.slot}"),
                                                Toast.LENGTH_SHORT
                                            ).show()
                                            dialogRef?.dismiss()
                                            onLoaded?.invoke()
                                        } else {
                                            setBusy(false, null)
                                            Toast.makeText(activity, formatError(op.error), Toast.LENGTH_SHORT).show()
                                        }
                                    }
                                }
                            }
                        }

                        btnRow.addView(saveBtn)
                        btnRow.addView(loadBtn)

                        if (slotInfo.exists) {
                            val delBtn = ImageButton(uiCtx).apply {
                                setImageResource(R.drawable.ic_action_delete)
                                scaleType = ImageView.ScaleType.CENTER_INSIDE
                                contentDescription = tr(
                                    "删除槽位 ${slotInfo.slot}",
                                    "スロット ${slotInfo.slot} を削除",
                                    "Delete Slot ${slotInfo.slot}"
                                )
                                val pad = dp(7)
                                setPadding(pad, pad, pad, pad)
                                UiKit.styleTonalAccentImageButton(this, warnColor)
                                layoutParams = LinearLayout.LayoutParams(dp(38), dp(36)).apply {
                                    marginStart = dp(6)
                                }
                                setOnClickListener {
                                    if (busy || dismissed || activity.isFinishing || activity.isDestroyed) {
                                        return@setOnClickListener
                                    }
                                    showDeleteConfirmDialog(slotInfo.slot)
                                }
                            }
                            btnRow.addView(delBtn)
                        }

                        rightCol.addView(titleTv)
                        rightCol.addView(metaTv)
                        rightCol.addView(btnRow)
                        card.addView(thumbView)
                        card.addView(rightCol)
                        slotsBox.addView(card)
                    }
                }
            }
        }

        setBusy(true, tr("正在读取槽位列表…", "スロット読込中…", "Loading slots…"))
        val dlg = dialogBuilder()
            .setTitle(tr("即时存档", "クイックセーブ", "Quick Save / Load"))
            .setView(scroll)
            .setNegativeButton(R.string.cancel, null)
            .show()
        dlg.setOnDismissListener {
            dismissed = true
            reloadGeneration.incrementAndGet()
            dismissConfirmDialog()
            clearSlotViewsAndRecycleBitmaps()
        }
        dialogRef = dlg
        reloadSlots()
    }
}
