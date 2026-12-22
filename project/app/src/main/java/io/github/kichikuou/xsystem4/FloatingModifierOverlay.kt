package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.text.Editable
import android.text.InputType
import android.text.TextWatcher
import android.util.TypedValue
import android.view.Gravity
import android.view.HapticFeedbackConstants
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import android.widget.Toast
import org.json.JSONObject
import java.io.File
import kotlin.math.abs

class FloatingModifierOverlay(private val activity: Activity) {

    private var rootOverlay: FrameLayout? = null
    private var floatingBtn: View? = null
    private var speedBadge: TextView? = null
    private var lastCheatCode: String = ""
    private val mainHandler = android.os.Handler(android.os.Looper.getMainLooper())
    private var pendingForceExit: Runnable? = null

    private val isZh: Boolean
        get() = AppSettings.resolveLocale(activity).language.startsWith("zh")
    private val isJa: Boolean
        get() = AppSettings.resolveLocale(activity).language.startsWith("ja")

    private fun tr(zh: String, ja: String, en: String): String = when {
        isZh -> zh
        isJa -> ja
        else -> en
    }

    private fun dp(v: Int): Int =
        (v * activity.resources.displayMetrics.density).toInt()

    private val trackedDialogs = mutableListOf<android.app.Dialog>()

    private fun trackDialog(dlg: android.app.Dialog) {
        trackedDialogs.removeAll { !it.isShowing }
        if (!trackedDialogs.contains(dlg)) {
            trackedDialogs.add(dlg)
        }
    }

    private fun dismissTrackedDialogs() {
        val copy = trackedDialogs.toList()
        trackedDialogs.clear()
        for (dlg in copy) {
            try {
                if (!activity.isDestroyed && dlg.isShowing) dlg.dismiss()
            } catch (_: Throwable) {
            }
        }
    }

    private fun currentGameAccentColor(): Int =
        (activity as? XSystem4Activity)?.currentGameAccentColor()
            ?: UiKit.primaryColor(activity)

    private fun dialogBuilder(): AlertDialog.Builder =
        object : AlertDialog.Builder(AppSettings.wrapDialogContext(activity)) {
            override fun create(): AlertDialog {
                val dlg = super.create()
                trackDialog(dlg)
                return dlg
            }

            override fun show(): AlertDialog {
                val dlg = super.show()
                UiKit.tintAlertDialog(dlg, currentGameAccentColor())
                trackDialog(dlg)
                return dlg
            }
        }

    private var pendingDismissOnConfirm: AlertDialog? = null
    private var highRiskConfirmOpened: Boolean = false

    private fun confirmHighRiskAction(
        actionLabel: String,
        detail: String? = null,
        isGlobalSave: Boolean = false,
        onConfirm: () -> Unit
    ) {
        if (activity.isFinishing || activity.isDestroyed) return
        highRiskConfirmOpened = true
        val parentForm = pendingDismissOnConfirm
        pendingDismissOnConfirm = null
        val warning = if (isGlobalSave) {
            tr(
                "此操作将永久写入全局解锁 / 鉴赏存档，执行后无法直接撤销。",
                "この操作は全体の解放・鑑賞セーブへ直接書き込みます。実行後は直接元に戻せません。",
                "This permanently writes global unlock/gallery save data and cannot be directly undone."
            )
        } else {
            tr(
                "此高危批量 / 拉满修改会直接改写当前游戏进度状态，执行后无法直接撤销（仅能通过读档恢复）。",
                "この高リスク一括・最大化変更は現在のゲーム状態を直接書き換えます。実行後はロード以外で元に戻せません。",
                "This high-risk batch/max modification directly alters live game state and cannot be directly undone without reloading a save."
            )
        }
        val message = buildString {
            append(actionLabel)
            if (!detail.isNullOrBlank()) {
                append("\n\n")
                append(detail)
            }
            append("\n\n")
            append(warning)
        }
        dialogBuilder()
            .setTitle(tr("确认高危修改", "高リスク変更の確認", "Confirm High-Risk Change"))
            .setMessage(message)
            .setPositiveButton(tr("确认执行", "実行する", "Confirm")) { _, _ ->
                if (parentForm?.isShowing == true) {
                    parentForm.dismiss()
                }
                onConfirm()
            }
            .setNegativeButton(tr("取消", "キャンセル", "Cancel"), null)
            .show()
    }

    private fun currentUiScaleGameKey(): String? =
        (activity as? XSystem4Activity)?.currentUiScaleGameKey()

    fun attach() {
        if (!GameModifierBridge.isFloatingEnabled(activity)) {
            return
        }

        val container = FrameLayout(activity).apply {
            layoutParams = FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
            isClickable = false
            isFocusable = false
        }
        rootOverlay = container

        val btn = buildFloatingButton()
        floatingBtn = btn
        container.addView(btn)
        refreshSpeedBadge()

        activity.addContentView(
            container,
            FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        )
    }

    fun cancelPendingForceExit() {
        pendingForceExit?.let { mainHandler.removeCallbacks(it) }
        pendingForceExit = null
    }

    fun detach() {
        cancelPendingForceExit()
        dismissTrackedDialogs()
        GamepadConfigDialog.dismissForContext(activity)
        speedBadge = null
        floatingBtn = null
        rootOverlay = null
    }

    fun syncVisibility() {
        if (GameModifierBridge.isFloatingEnabled(activity)) {
            if (rootOverlay == null) {
                attach()
            } else {
                floatingBtn?.visibility = View.VISIBLE
                refreshSpeedBadge()
            }
        } else {
            floatingBtn?.visibility = View.GONE
        }
    }

    private var speedBadgeDrawable: GradientDrawable? = null
    private var speedBadgeStyledAccent: Int? = null

    fun refreshSpeedBadge(previewPct: Int? = null) {
        val badge = speedBadge ?: return
        if ((activity as? XSystem4Activity)?.isLegacySystem3GameCached() == true) {
            badge.visibility = View.GONE
            return
        }
        val pct = GameModifierBridge.clampGameSpeed(
            previewPct ?: GameModifierBridge.getGameSpeedPercent(activity, currentUiScaleGameKey())
        )
        if (pct == GameModifierBridge.DEFAULT_GAME_SPEED_PCT) {
            if (badge.visibility != View.GONE) {
                badge.visibility = View.GONE
            }
            return
        }
        val accent = currentGameAccentColor()
        val label = GameModifierBridge.formatGameSpeed(pct, compact = true)
        if (badge.text != label) {
            badge.text = label
        }
        if (speedBadgeStyledAccent != accent || speedBadgeDrawable == null) {
            speedBadgeStyledAccent = accent
            badge.setTextColor(UiKit.contrastOn(accent))
            val bg = speedBadgeDrawable ?: GradientDrawable().apply {
                cornerRadius = dp(8).toFloat()
                setStroke(dp(1).coerceAtLeast(1), 0xAA000000.toInt())
            }.also { speedBadgeDrawable = it }
            bg.setColor(accent)
            if (badge.background !== bg) {
                badge.background = bg
            }
        }
        if (badge.visibility != View.VISIBLE) {
            badge.visibility = View.VISIBLE
        }
    }

    @JvmName("getSpeedBadgeForTest")
    internal fun getSpeedBadgeForTest(): TextView? = speedBadge

    private fun buildFloatingButton(): View {
        val sizePx = dp(40)
        val padPx = dp(6)
        val wrapper = FrameLayout(activity).apply {
            alpha = 0.8f
            clipChildren = false
            clipToPadding = false
            contentDescription = tr("悬浮窗修改器", "改造", "Modifier")
        }

        val iconView = ImageView(activity).apply {
            setImageResource(R.drawable.ic_launcher)
            scaleType = ImageView.ScaleType.FIT_CENTER
            setPadding(padPx, padPx, padPx, padPx)
            background = GradientDrawable().apply {
                cornerRadius = dp(20).toFloat()
                setColor(0x88000000.toInt())
                setStroke(dp(1), 0x55FFFFFF)
            }
            layoutParams = FrameLayout.LayoutParams(
                sizePx,
                sizePx,
                Gravity.TOP or Gravity.CENTER_HORIZONTAL
            )
        }
        wrapper.addView(iconView)

        val badge = TextView(activity).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_DIP, 9.5f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            includeFontPadding = false
            setPadding(dp(5), dp(1), dp(5), dp(1))
            visibility = View.GONE
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP or Gravity.CENTER_HORIZONTAL
            ).apply {
                topMargin = dp(30)
            }
        }
        speedBadge = badge
        wrapper.addView(badge)

        val lp = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.WRAP_CONTENT,
            FrameLayout.LayoutParams.WRAP_CONTENT,
            Gravity.TOP or Gravity.START
        ).apply {
            leftMargin = dp(12)
            topMargin = dp(12)
        }
        wrapper.layoutParams = lp

        var downRawX = 0f
        var downRawY = 0f
        var startLeft = 0
        var startTop = 0
        var dragging = false

        wrapper.setOnTouchListener { v, event ->
            val params = v.layoutParams as FrameLayout.LayoutParams
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downRawX = event.rawX
                    downRawY = event.rawY
                    startLeft = params.leftMargin
                    startTop = params.topMargin
                    dragging = false
                    v.alpha = 1.0f
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    val dx = (event.rawX - downRawX).toInt()
                    val dy = (event.rawY - downRawY).toInt()
                    if (abs(dx) > dp(6) || abs(dy) > dp(6)) {
                        dragging = true
                    }
                    if (dragging) {
                        val parentW = (rootOverlay?.width ?: activity.resources.displayMetrics.widthPixels)
                        val parentH = (rootOverlay?.height ?: activity.resources.displayMetrics.heightPixels)
                        val targetLeft = (startLeft + dx).coerceIn(0, (parentW - v.width).coerceAtLeast(0))
                        val targetTop = (startTop + dy).coerceIn(0, (parentH - v.height).coerceAtLeast(0))
                        v.translationX = (targetLeft - startLeft).toFloat()
                        v.translationY = (targetTop - startTop).toFloat()
                    }
                    true
                }
                MotionEvent.ACTION_UP -> {
                    v.alpha = 0.8f
                    if (!dragging) {
                        showMainModifierDialog()
                    } else {
                        params.leftMargin = startLeft + v.translationX.toInt()
                        params.topMargin = startTop + v.translationY.toInt()
                        v.translationX = 0f
                        v.translationY = 0f
                        v.layoutParams = params
                    }
                    true
                }
                MotionEvent.ACTION_CANCEL -> {
                    v.alpha = 0.8f
                    v.translationX = 0f
                    v.translationY = 0f
                    dragging = false
                    true
                }
                else -> false
            }
        }
        return wrapper
    }

    fun openMainMenu() {
        showMainModifierDialog()
    }

    private fun readLiveJson(): JSONObject {
        return try {
            JSONObject(GameModifierBridge.nativeGetLiveStateJson())
        } catch (_: Throwable) {
            JSONObject()
        }
    }

    private fun sendAction(act: JSONObject, toastMsg: String?) {
        try {
            GameModifierBridge.nativeApplyLiveAction(act.toString())
            if (!toastMsg.isNullOrEmpty()) {
                Toast.makeText(activity, toastMsg, Toast.LENGTH_SHORT).show()
            }
        } catch (_: Throwable) {
        }
    }

    private fun triggerDisableStreamerModeInGame(inGame: Boolean) {
        GameModifierBridge.setDisableStreamerModeEnabled(activity, true)
        sendAction(
            JSONObject()
                .put("streamerMode", 0)
                .put("streamerPopup", true),
            if (inGame) null else tr("已关闭主播模式", "配信者モードを解除しました", "Streamer mode disabled")
        )
    }

    private fun showMainModifierDialog() {
        if (activity.isFinishing || activity.isDestroyed) return
        val xsAct = activity as? XSystem4Activity
        val isLegacySystem3 = xsAct?.isLegacySystem3GameCached() == true
        val aiCfg = xsAct?.currentAiTranslateEffectiveConfig()
            ?: AiTranslateConfig.load(activity).effectiveForGame(activity, null)
        val aiModeShort = if (aiCfg.isInjectMode) {
            tr("注入", "注入", "Inject")
        } else {
            tr("浮窗", "字幕", "Overlay")
        }
        val aiItemLabel = if (aiCfg.enabled) {
            tr("AI 翻译 · 开（$aiModeShort）", "AI 翻訳 · ON（$aiModeShort）", "AI Translate · ON ($aiModeShort)")
        } else {
            tr("AI 翻译 · 关", "AI 翻訳 · OFF", "AI Translate · OFF")
        }
        val aiItemAction: () -> Unit = {
            val updated = xsAct?.toggleAiTranslateEnabled()
            val enabledNow = updated?.enabled == true
            val msg = when {
                enabledNow && !updated!!.isReadyToTranslate() ->
                    activity.getString(R.string.ai_translate_overlay_need_setup)
                enabledNow ->
                    tr("AI 翻译已开启（$aiModeShort）", "AI 翻訳 ON（$aiModeShort）", "AI Translate ON ($aiModeShort)")
                else ->
                    tr("AI 翻译已关闭", "AI 翻訳 OFF", "AI Translate OFF")
            }
            val duration = if (enabledNow && updated?.isReadyToTranslate() == false) {
                Toast.LENGTH_LONG
            } else {
                Toast.LENGTH_SHORT
            }
            Toast.makeText(activity, msg, duration).show()
        }

        val showTransparentToggle = aiCfg.enabled && !aiCfg.isInjectMode
        val transparentItemLabel = if (aiCfg.overlayTransparent) {
            tr("译文透明模式（仅译文）· 开", "透明字幕モード（訳文のみ）· ON", "Transparent Subtitle · ON")
        } else {
            tr("译文透明模式（仅译文）· 关", "透明字幕モード（訳文のみ）· OFF", "Transparent Subtitle · OFF")
        }
        val transparentItemAction: () -> Unit = {
            val updated = xsAct?.toggleAiOverlayTransparent()
            val onNow = updated?.overlayTransparent == true
            Toast.makeText(
                activity,
                if (onNow) tr("已开启透明模式（仅显示译文）", "透明モードON（訳文のみ表示）", "Transparent mode ON")
                else tr("已关闭透明模式（恢复控制栏）", "透明モードOFF（ツールバー表示）", "Transparent mode OFF"),
                Toast.LENGTH_SHORT
            ).show()
        }
        val lockItemLabel = if (aiCfg.overlayLocked) {
            tr("译文位置锁定 · 开", "字幕位置ロック · ON", "Subtitle Position Lock · ON")
        } else {
            tr("译文位置锁定 · 关", "字幕位置ロック · OFF", "Subtitle Position Lock · OFF")
        }
        val lockItemAction: () -> Unit = {
            val updated = xsAct?.toggleAiOverlayLocked()
            val lockedNow = updated?.overlayLocked == true
            Toast.makeText(
                activity,
                if (lockedNow) activity.getString(R.string.ai_translate_locked_toast)
                else activity.getString(R.string.ai_translate_unlocked_toast),
                Toast.LENGTH_SHORT
            ).show()
        }

        val screenshotActionLabel = tr("一键纯净截图", "ワンタップクリーンショット", "One-Tap Clean Screenshot")
        val screenshotAction: () -> Unit = {
            dismissTrackedDialogs()
            if (xsAct != null) {
                val decor = xsAct.window?.decorView
                if (decor != null) {
                    decor.postDelayed({
                        if (!xsAct.isFinishing && !xsAct.isDestroyed) {
                            xsAct.captureCleanScreenshot()
                        }
                    }, 120L)
                } else {
                    xsAct.captureCleanScreenshot()
                }
            }
        }
        val screenshotOverlayKey = currentUiScaleGameKey()
        val screenshotOverlayEnabled = GameModifierBridge.isScreenshotOverlayEnabled(activity, screenshotOverlayKey)
        val screenshotOverlayLabel = if (screenshotOverlayEnabled) {
            tr("纯净截图悬浮窗 · 开", "スクショ浮遊ボタン · ON", "Screenshot Overlay · ON")
        } else {
            tr("纯净截图悬浮窗 · 关", "スクショ浮遊ボタン · OFF", "Screenshot Overlay · OFF")
        }
        val screenshotOverlayAction: () -> Unit = {
            val next = !GameModifierBridge.isScreenshotOverlayEnabled(activity, screenshotOverlayKey)
            GameModifierBridge.setScreenshotOverlayEnabled(activity, screenshotOverlayKey, next)
            xsAct?.setScreenshotOverlayVisible(next)
            Toast.makeText(
                activity,
                if (next) tr("纯净截图悬浮窗已开启", "スクショ浮遊ボタンを表示しました", "Screenshot Overlay ON")
                else tr("纯净截图悬浮窗已关闭", "スクショ浮遊ボタンを非表示にしました", "Screenshot Overlay OFF"),
                Toast.LENGTH_SHORT
            ).show()
        }

        val quickCloseActionLabel = tr("快速关闭游戏…", "ゲームを終了…", "Quick Close Game…")
        val quickCloseAction: () -> Unit = {
            dialogBuilder()
                .setTitle(R.string.game_close_title)
                .setMessage(R.string.game_close_message)
                .setPositiveButton(R.string.ok) { dialog, _ ->
                    xsAct?.setCtrlSkipLatched(false)
                    if (xsAct != null) {
                        xsAct.syncLockMasksFromNativeForExit()
                    } else {
                        try {
                            GameModifierBridge.syncLockMaskFromNative(activity)
                        } catch (_: Throwable) {
                        }
                    }
                    try {
                        dialog.dismiss()
                    } catch (_: Throwable) {
                    }
                    floatingBtn?.visibility = View.GONE
                    detach()
                    xsAct?.resumeNativeForCleanQuit()
                    val dispatched = GameModifierBridge.quitGame()
                    val forceExit = Runnable {
                        pendingForceExit = null
                        xsAct?.flushStateBeforeForceExit()
                        GameCatalog.clearRunningGameRoot(activity)
                        try {
                            activity.sendBroadcast(
                                Intent(GameCatalog.ACTION_GAME_PROCESS_EXITED)
                                    .setPackage(activity.packageName)
                            )
                        } catch (_: Throwable) {
                        }
                        try {
                            if (!activity.isFinishing && !activity.isDestroyed) {
                                activity.finishAndRemoveTask()
                            }
                        } catch (_: Throwable) {
                        }
                        android.os.Process.killProcess(android.os.Process.myPid())
                    }
                    if (!dispatched) {
                        forceExit.run()
                    } else {
                        pendingForceExit = forceExit
                        mainHandler.postDelayed(forceExit, 1500L)
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        }

        val legacySys3CatalogSpec = if (isLegacySystem3) {
            xsAct?.currentGenericModifierGameId()
                ?.let { GenericModifierRegistry.find(it) }
                ?.takeIf { it.isSystem3 }
        } else {
            null
        }
        val j = readLiveJson()
        val legacySys3Spec = if (isLegacySystem3) {
            legacySys3CatalogSpec
                ?: GenericModifierRegistry.find(j.optString("game"))?.takeIf { it.isSystem3 }
        } else {
            null
        }

        if (isLegacySystem3 && legacySys3Spec == null) {
            val sys3Entries = mutableListOf(
                OverlayMenuItem("ai_translate", aiItemLabel, aiItemAction)
            )
            if (showTransparentToggle || aiCfg.overlayTransparent) {
                sys3Entries.add(OverlayMenuItem("ai_transparent", transparentItemLabel, transparentItemAction))
            }
            if (showTransparentToggle || aiCfg.overlayLocked) {
                sys3Entries.add(OverlayMenuItem("ai_lock", lockItemLabel, lockItemAction))
            }
            sys3Entries.add(OverlayMenuItem("quick_close", quickCloseActionLabel, quickCloseAction))
            sys3Entries.add(OverlayMenuItem("screenshot", screenshotActionLabel, screenshotAction))
            sys3Entries.add(OverlayMenuItem("screenshot_overlay", screenshotOverlayLabel, screenshotOverlayAction))
            sys3Entries.addAll(
                listOf(
                    OverlayMenuItem("touch_guide", tr("触屏操作说明…", "タッチ操作ガイド…", "Touch Controls Guide…")) {
                        TouchControlsGuide.showDialog(
                            activity = activity,
                            initialEngine = TouchControlsGuide.resolveEngine(
                                gameDir = null,
                                isSystem3x = true,
                                isLegacySystem3 = true
                            ),
                            accentColor = currentGameAccentColor(),
                            onDialogCreated = ::trackDialog
                        )
                    },
                    OverlayMenuItem("hide_orb", tr("隐藏悬浮图标", "アイコンを非表示", "Hide Floating Icon")) {
                        floatingBtn?.visibility = View.GONE
                        Toast.makeText(activity, tr("已隐藏悬浮图标", "非表示にしました", "Hidden"), Toast.LENGTH_SHORT).show()
                    }
                )
            )
            showReorderableMenuDialog(
                titleText = tr("修改器", "ゲームメニュー", "Menu"),
                defaultEntries = sys3Entries
            )
            return
        }

        if (!isLegacySystem3) {
            xsAct?.setCtrlSkipLatched(false)
        }
        val ctrlEnabled = GameModifierBridge.isCtrlOverlayEnabled(activity)
        val ctrlVisible = ctrlEnabled && (xsAct?.isCtrlOverlayCurrentlyVisible()
            ?: GameModifierBridge.isCtrlOverlayVisible(activity))
        val isSys35Engine = !isLegacySystem3 && (xsAct?.isSystem3xGame() == true)
        val rawGenericSpec = legacySys3Spec
            ?: GenericModifierRegistry.find(j.optString("game"))
            ?: xsAct?.currentGenericModifierGameId()?.let { GenericModifierRegistry.find(it) }
        val genericSpec = when {
            isLegacySystem3 -> rawGenericSpec?.takeIf { it.isSystem3 }
            isSys35Engine -> rawGenericSpec?.takeIf { it.isSystem35 }
            else -> rawGenericSpec
        }
        val isEvenicleFamily = genericSpec == null &&
            (j.optBoolean("isEvenicle", false) || (xsAct?.isEvenicleFamilyGame() ?: false))
        val isNonModifierBuiltIn = genericSpec == null && !isEvenicleFamily && (xsAct?.isNonModifierBuiltInGame() ?: false)
        val isDohnaDohna = genericSpec == null && !isEvenicleFamily && !isNonModifierBuiltIn && j.optBoolean("isDohnaDohna", xsAct?.isDohnaDohnaGame() ?: false)
        val isEvenicle = isEvenicleFamily && !isDohnaDohna
        val isSengokuRance = genericSpec == null && !isNonModifierBuiltIn && !isDohnaDohna && !isEvenicle && j.optBoolean("isSengokuRance", xsAct?.isSengokuRanceGame() ?: false)
        val isRance01 = genericSpec == null && !isNonModifierBuiltIn && !isDohnaDohna && !isEvenicle && !isSengokuRance && j.optBoolean("isRance01", xsAct?.isRance01Game() ?: false)
        val isRance02 = genericSpec == null && !isNonModifierBuiltIn && !isDohnaDohna && !isEvenicle && !isSengokuRance && !isRance01 && j.optBoolean("isRance02", xsAct?.isRance02Game() ?: false)
        val isRance03 = genericSpec == null && !isNonModifierBuiltIn && !isDohnaDohna && !isEvenicle && !isSengokuRance && !isRance01 && !isRance02 && j.optBoolean("isRance03", xsAct?.isRance03Game() ?: false)
        val isRance08 = genericSpec == null && !isNonModifierBuiltIn && !isDohnaDohna && !isEvenicle && !isSengokuRance && !isRance01 && !isRance02 && !isRance03 && j.optBoolean("isRance08", xsAct?.isRance08Game() ?: false)
        val isRance09 = genericSpec == null && !isNonModifierBuiltIn && !isDohnaDohna && !isEvenicle && !isSengokuRance && !isRance01 && !isRance02 && !isRance03 && !isRance08 && j.optBoolean("isRance09", xsAct?.isRance09Game() ?: false)
        val isEscalayer = genericSpec == null && !isNonModifierBuiltIn && !isDohnaDohna && !isEvenicle && !isSengokuRance && !isRance01 && !isRance02 && !isRance03 && !isRance08 && !isRance09 &&
            (j.optString("game") == "escalayer" || (xsAct?.isEscalayerGame() ?: false))
        val isSys3x = xsAct?.isSystem3xGame() ?: (isEscalayer || (genericSpec?.usesStringActions == true))
        val isRance10 = genericSpec == null && !isNonModifierBuiltIn && !isDohnaDohna && !isEvenicle && !isSengokuRance && !isRance01 && !isRance02 && !isRance03 && !isRance08 && !isRance09 && !isEscalayer && !isSys3x &&
            j.optBoolean("isRance10", xsAct?.isRance10Game() ?: false)
        val inGame = j.optBoolean("inGame", false)
        val inBattle = j.optBoolean("inBattle", false)
        val savedMask = if (isRance10) GameModifierBridge.getSavedLockMask(activity) else 0
        val lockCount = if (isRance10) GameModifierBridge.getLiveLockCount(activity) else 0
        val dohnaLockCount = if (isDohnaDohna) GameModifierBridge.getDohnaLiveLockCount(activity) else 0
        val evenicleLockCount = if (isEvenicle) GameModifierBridge.getEvenicleLiveLockCount(activity) else 0
        val srLockCount = if (isSengokuRance) GameModifierBridge.getSrLiveLockCount(activity) else 0
        val r01LockCount = if (isRance01) GameModifierBridge.getR01LiveLockCount(activity) else 0
        val r02LockCount = if (isRance02) GameModifierBridge.getR02LiveLockCount(activity) else 0
        val r03LockCount = if (isRance03) GameModifierBridge.getR03LiveLockCount(activity) else 0
        val r08LockCount = if (isRance08) GameModifierBridge.getR08LiveLockCount(activity) else 0
        val r09LockCount = if (isRance09) GameModifierBridge.getR09LiveLockCount(activity) else 0
        val escLockCount = if (isEscalayer) GameModifierBridge.getEscLiveLockCount(activity) else 0
        val genericLockCount = genericSpec?.let { GameModifierBridge.getGenericLiveLockCount(activity, it.id) } ?: 0
        val streamerLockOff = (savedMask and GameModifierBridge.LOCK_DISABLE_STREAMER_MODE) != 0
        val liveStreamerMode = j.optInt("streamerMode", if (streamerLockOff) 0 else 1)
        val isStreamerDisabled = if (j.has("streamerMode")) (liveStreamerMode == 0) else streamerLockOff

        val titleText = if (genericSpec != null) {
            val gName = genericSpec.name.resolve(isZh, isJa)
            if (!genericSpec.usesStringActions && !inGame) {
                tr("$gName · 未进入游戏", "$gName · 未開始", "$gName · Title")
            } else {
                val stats = genericSpec.summaryFields.mapNotNull { (k, lbl) ->
                    if (j.has(k)) "${lbl.resolve(isZh, isJa)}:${j.optInt(k, 0)}" else null
                }
                if (stats.isNotEmpty()) "$gName · ${stats.joinToString(" · ")}"
                else tr("$gName · 锁定 $genericLockCount 项", "$gName · ロック $genericLockCount", "$gName · Locks:$genericLockCount")
            }
        } else if (isDohnaDohna) {
            if (!inGame) {
                tr("修改器 · 未进入存档", "改造 · 未ロード", "Modifier · Not Loaded")
            } else if (inBattle) {
                val bTurn = j.optInt("battleTurn", 1)
                val eCnt = j.optInt("enemyCount", 0)
                val eHp = j.optInt("enemyTotalHp", 0)
                tr(
                    "修改器 · 战斗T$bTurn · 敌${eCnt}名 · HP:$eHp",
                    "改造 · 戦闘T$bTurn · 敵${eCnt}体 · HP:$eHp",
                    "Modifier · Battle T$bTurn · Enemy HP:$eHp"
                )
            } else {
                val turn = j.optInt("turn", 1)
                val money = j.optInt("money", 0)
                val tp = j.optInt("tp", 0)
                val tpMax = j.optInt("tpMax", 0)
                tr(
                    "修改器 · 第${turn}天 · 资金:$money · TP:$tp/$tpMax",
                    "改造 · ${turn}日目 · 資金:$money · TP:$tp/$tpMax",
                    "Modifier · Day $turn · Money:$money · TP:$tp/$tpMax"
                )
            }
        } else if (isEvenicle) {
            if (!inGame) {
                tr("修改器 · 未进入游戏", "改造 · 未開始", "Modifier · Not In Game")
            } else if (inBattle) {
                val eCnt = j.optInt("enemyCount", 0)
                val eHp = j.optInt("enemyTotalHp", 0)
                tr(
                    "修改器 · 战斗中 · 敌${eCnt}名 · HP:$eHp",
                    "改造 · 戦闘中 · 敵${eCnt}体 · HP:$eHp",
                    "Modifier · Battle · Enemy HP:$eHp"
                )
            } else {
                val money = j.optInt("money", 0)
                val encNow = j.optInt("encountNow", 0)
                val encMax = j.optInt("encountMax", 0)
                tr(
                    "修改器 · 所持金:$money · 遇敌:$encNow/$encMax",
                    "改造 · 所持金:$money · 遭遇:$encNow/$encMax",
                    "Modifier · Gold:$money · Enc:$encNow/$encMax"
                )
            }
        } else if (isSengokuRance) {
            if (!inGame) {
                tr("修改器 · 未进入游戏", "改造 · 未開始", "Modifier · Not In Game")
            } else if (inBattle) {
                val turn = j.optInt("turn", 0)
                val eCnt = j.optInt("enemyCount", 0)
                val eTroops = j.optInt("enemyTotalTroops", 0)
                tr(
                    "修改器 · 合战中 T$turn · 敌${eCnt}名(兵:$eTroops)",
                    "改造 · 合戦 T$turn · 敵${eCnt}隊(兵:$eTroops)",
                    "Modifier · Battle T$turn · Enemy Troops:$eTroops"
                )
            } else {
                val turn = j.optInt("turn", 0)
                val gold = j.optInt("gold", 0)
                val ap = j.optInt("ap", 0)
                val apMax = j.optInt("apMax", 0)
                val sat = j.optInt("satisfaction", 0)
                tr(
                    "修改器 · T$turn · 金:$gold · 行:$ap/$apMax · 满足:$sat",
                    "改造 · T$turn · 金:$gold · 行:$ap/$apMax · 満足:$sat",
                    "Modifier · T$turn · Gold:$gold · AP:$ap/$apMax"
                )
            }
        } else if (isRance01) {
            if (j.optBoolean("inGame", false)) {
                val lv = j.optInt("level", 1)
                val maxLv = j.optInt("maxLevel", 1)
                val hp = j.optInt("hp", 0)
                val maxHp = j.optInt("maxHp", 0)
                val gold = j.optInt("gold", 0)
                val luck = j.optInt("luck", 0)
                val day = j.optInt("day", 1)
                tr(
                    "兰斯 Lv$lv/$maxLv · HP $hp/$maxHp · 幸运$luck · 金$gold · 第${day}天 · 锁定$r01LockCount",
                    "Lv$lv/$maxLv · HP $hp/$maxHp · 運$luck · 金$gold · ${day}日目 · ロック$r01LockCount",
                    "Lv$lv/$maxLv · HP $hp/$maxHp · Gold $gold · Day $day · Locks:$r01LockCount"
                )
            } else {
                tr(
                    "兰斯01 · 标题界面 · 锁定$r01LockCount",
                    "ランス01 · タイトル画面 · ロック$r01LockCount",
                    "Rance 01 · Title · Locks:$r01LockCount"
                )
            }
        } else if (isRance02) {
            val encRate = j.optInt("encountRate", 100)
            val noEnc = (GameModifierBridge.getSavedR02LockMask(activity) and GameModifierBridge.LOCK_R02_NO_ENCOUNT) != 0
            val encLabel = if (noEnc) "0%" else "${encRate}%"
            if (j.optBoolean("inGame", false)) {
                val gold = j.optInt("gold", 0)
                val karma = j.optInt("karma", 0)
                val cnt = j.optInt("r02CharaCount", 0)
                tr(
                    "兰斯02 · 金币$gold · 因果$karma · 遇敌$encLabel · ${cnt}人 · 锁定$r02LockCount",
                    "ランス02 · 金$gold · カルマ$karma · 遭遇$encLabel · ${cnt}人 · ロック$r02LockCount",
                    "Rance 02 · Gold $gold · Karma $karma · Enc:$encLabel · Party:$cnt · Locks:$r02LockCount"
                )
            } else {
                tr(
                    "兰斯02 · 标题界面 · 遇敌$encLabel · 锁定$r02LockCount",
                    "ランス02 · タイトル画面 · 遭遇$encLabel · ロック$r02LockCount",
                    "Rance 02 · Title · Enc:$encLabel · Locks:$r02LockCount"
                )
            }
        } else if (isRance03) {
            if (!inGame) {
                tr("修改器 · 未进入游戏", "改造 · 未開始", "Modifier · Not In Game")
            } else {
                val gold = j.optInt("gold", 0)
                val cnt = j.optInt("r03JoinedCount", 0)
                tr(
                    "修改器 · 出击${cnt}人 · 金:$gold",
                    "改造 · 仲間${cnt}人 · 金:$gold",
                    "Modifier · Party:$cnt · Gold:$gold"
                )
            }
        } else if (isRance08) {
            if (!inGame) {
                tr("修改器 · 未进入游戏", "改造 · 未開始", "Modifier · Not In Game")
            } else {
                val gold = j.optInt("gold", 0)
                val fame = j.optInt("fame", 0)
                val mag = j.optInt("magnum", 0)
                val cnt = j.optInt("r08CharaCount", 0)
                tr(
                    "修改器 · 队友${cnt}人 · 金:$gold · 声望:$fame · 魔剑:$mag",
                    "改造 · 仲間${cnt}人 · 金:$gold · 名声:$fame",
                    "Modifier · Party:$cnt · Gold:$gold · Fame:$fame"
                )
            }
        } else if (isRance09) {
            if (!inGame) {
                tr("修改器 · 未进入游戏", "改造 · 未開始", "Modifier · Not In Game")
            } else {
                val gold = j.optInt("gold", 0)
                val sp = j.optInt("seimaPoint", 0)
                val ss = j.optInt("seimaStone", 0)
                val cnt = j.optInt("r09CharaCount", 0)
                tr(
                    "修改器 · 队员${cnt}人 · 金:$gold · 圣魔:$sp/$ss",
                    "改造 · 隊員${cnt}人 · 金:$gold · 聖魔:$sp/$ss",
                    "Modifier · Party:$cnt · Gold:$gold · Seima:$sp/$ss"
                )
            }
        } else if (isEscalayer) {
            val hp = j.optInt("hp", 0)
            val hpMax = j.optInt("hpMax", 0)
            val atk = j.optInt("atk", 0)
            val def = j.optInt("def", 0)
            val love = j.optInt("love", 0)
            val lib = j.optInt("libido", 0)
            tr(
                "修改器 · HP:$hp/$hpMax · 攻:$atk 防:$def · 欲:$lib · 爱:$love",
                "改造 · HP:$hp/$hpMax · 攻:$atk 防:$def · 愛:$love",
                "Modifier · HP:$hp/$hpMax · ATK:$atk DEF:$def"
            )
        } else if (!isRance10 || !inGame) {
            tr("修改器", "ゲーム改造", "Modifier")
        } else if (inBattle) {
            val ap = j.optInt("battleAp", 0)
            val eHp = j.optInt("enemyHp", 0)
            val pHp = j.optInt("partyHp", 0)
            tr("修改器 · 战斗 AP:$ap · 敌HP:$eHp · 我HP:$pHp", "改造 · 戦闘 AP:$ap · 敵HP:$eHp", "Modifier · Battle AP:$ap")
        } else {
            val turn = j.optInt("turn", 0)
            val food = j.optInt("foodTicket", 0)
            val pHp = j.optInt("partyHp", 0)
            tr("修改器 · 回合$turn · 食券:$food · HP:$pHp", "改造 · T:$turn · 食券:$food · HP:$pHp", "Modifier · Turn:$turn · HP:$pHp")
        }

        val streamerItemLabel = if (isStreamerDisabled) {
            tr("关闭主播模式 · 已关闭", "配信者モード解除 · OFF", "Disable Streamer Mode · OFF")
        } else {
            tr("关闭主播模式", "配信者モード解除", "Disable Streamer Mode")
        }

        val ctrlItemLabel = if (ctrlVisible) {
            tr("Ctrl 快进键 · 已显示", "Ctrl早送り · 表示中", "Ctrl Skip · Shown")
        } else {
            tr("Ctrl 快进键 · 已隐藏", "Ctrl早送り · 非表示", "Ctrl Skip · Hidden")
        }
        val ctrlEdgeToggleEnabled = GameModifierBridge.isCtrlEdgeToggleEnabled(activity)
        val ctrlEdgeItemLabel = if (ctrlEdgeToggleEnabled) {
            tr("触碰黑边显隐 Ctrl · 开", "黒帯タップでCtrl切替 · ON", "Tap Edge to Toggle Ctrl · ON")
        } else {
            tr("触碰黑边显隐 Ctrl · 关", "黒帯タップでCtrl切替 · OFF", "Tap Edge to Toggle Ctrl · OFF")
        }

        val uiScaleGameKey = currentUiScaleGameKey()
        val activeFontPath = currentGameFontPath()
        val speedPct = GameModifierBridge.getGameSpeedPercent(activity, uiScaleGameKey)
        val speedLabel = GameModifierBridge.formatGameSpeed(speedPct)
        val audioMixerCfg = GameModifierBridge.getAudioMixerConfig(activity, uiScaleGameKey)
        val audioMixerBadge = GameModifierBridge.formatAudioMixerBadge(audioMixerCfg, ::tr)
        val fontPct = xsAct?.currentGameFontIdOrNull()?.let {
            FontAdjustments.effectiveFontSizePercentForFontId(activity, uiScaleGameKey, it)
        } ?: FontAdjustments.effectiveFontSizePercentForPath(activity, uiScaleGameKey, activeFontPath)
        val sbPct = GameModifierBridge.getScrollbarScalePercent(activity, uiScaleGameKey)

        val menuEntries = mutableListOf<OverlayMenuItem>()
        if (!isLegacySystem3) {
            menuEntries.add(
                OverlayMenuItem("speed", tr("游戏倍速 · $speedLabel…", "ゲーム速度 · $speedLabel…", "Game Speed · $speedLabel…")) { showGameSpeedDialog() }
            )
            if (!isSys3x) {
                menuEntries.add(
                    OverlayMenuItem("quicksave", tr("即时存档…", "クイックセーブ…", "Quick Save / Load…")) { showQuickSaveDialog() }
                )
            }
            menuEntries.add(
                OverlayMenuItem("audio", tr("独立混音器 · $audioMixerBadge…", "オーディオミキサー · $audioMixerBadge…", "Audio Mixer · $audioMixerBadge…")) {
                    showAudioMixerDialog(isSys3x)
                }
            )
        }
        if (isRance10) {
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $lockCount 项…", "リアルタイムロック · $lockCount 項目…", "Live Locks · $lockCount…")) { showLocksDialog() },
                    OverlayMenuItem("mod_items", tr("自选卡牌（已拥有）…", "カード選択（所持済）…", "Card Picker (Owned)…")) { showSrItemsDialog() }
                )
            )
        } else if (isDohnaDohna) {
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $dohnaLockCount 项…", "リアルタイムロック · $dohnaLockCount 項目…", "Live Locks · $dohnaLockCount…")) { showDohnaLocksDialog() },
                    OverlayMenuItem("mod_cheats", tr("常用作弊…", "定番チート…", "Common Cheats…")) { showDohnaCommonCheatsDialog() },
                    OverlayMenuItem("mod_battle", tr("战斗指令…", "戦闘クイック…", "Battle Actions…")) { showDohnaBattleQuickDialog() },
                    OverlayMenuItem("mod_resources", tr("经营与资源…", "経営・資金…", "Economy & Resources…")) { showDohnaEditEconomyDialog() },
                    OverlayMenuItem("mod_chars", tr("战斗成员…", "戦闘メンバー…", "Party Members…")) { showDohnaSelectPlayerDialog() },
                    OverlayMenuItem("mod_workers", tr("春销人材…", "ハルウリ人材…", "Brothel Workers…")) { showDohnaSelectWorkerDialog() },
                    OverlayMenuItem("mod_items", tr("自选物品与徽章…", "アイテム・バッジ選択…", "Item & Badge Picker…")) { showSrItemsDialog() }
                )
            )
        } else if (isEvenicle) {
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $evenicleLockCount 项…", "リアルタイムロック · $evenicleLockCount 項目…", "Live Locks · $evenicleLockCount…")) { showEvenicleLocksDialog() },
                    OverlayMenuItem("mod_cheats", tr("常用作弊…", "定番チート…", "Common Cheats…")) { showEvenicleCommonCheatsDialog() },
                    OverlayMenuItem("mod_battle", tr("战斗指令…", "戦闘クイック…", "Battle Actions…")) { showEvenicleBattleQuickDialog() },
                    OverlayMenuItem("mod_resources", tr("修改所持金…", "所持金変更…", "Edit Gold…")) { showEvenicleEditMoneyDialog() },
                    OverlayMenuItem("mod_chars", tr("角色属性…", "キャラ編集…", "Edit Characters…")) { showEvenicleSelectCharDialog() },
                    OverlayMenuItem("mod_items", tr("自选物品…", "アイテム選択…", "Item Picker…")) { showSrItemsDialog() }
                )
            )
        } else if (isSengokuRance) {
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $srLockCount 项…", "リアルタイムロック · $srLockCount 項目…", "Live Locks · $srLockCount…")) { showSrLocksDialog() },
                    OverlayMenuItem("mod_cheats", tr("常用作弊与二周目解锁…", "定番チート・2周目解放…", "Common Cheats & NG+…")) { showSrCommonCheatsDialog() },
                    OverlayMenuItem("mod_battle", tr("战斗指令…", "戦闘クイック…", "Battle Actions…")) { showSrBattleQuickDialog() },
                    OverlayMenuItem("mod_resources", tr("资源与合战数值…", "資源・行動設定…", "Resources & AP…")) { showSrEditResourcesDialog() },
                    OverlayMenuItem("mod_chars", tr("武将属性…", "武将編集…", "Edit Generals…")) { showSrSelectCharDialog() },
                    OverlayMenuItem("mod_items", tr("自选物品…", "アイテム選択…", "Item Picker…")) { showSrItemsDialog() }
                )
            )
        } else if (isRance01) {
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $r01LockCount 项…", "リアルタイムロック · $r01LockCount 項目…", "Live Locks · $r01LockCount…")) { showR01LocksDialog() },
                    OverlayMenuItem("mod_cheats", tr("常用作弊与全CG解锁…", "定番チート・CG解放…", "Common Cheats & CG…")) { showR01CommonCheatsDialog() },
                    OverlayMenuItem("mod_resources", tr("数值与芯片编辑…", "能力・チップ編集…", "Edit Stats & Chips…")) { showR01EditStatsDialog() },
                    OverlayMenuItem("mod_items", tr("自选芯片…", "チップ選択…", "Chip Picker…")) { showSrItemsDialog() }
                )
            )
        } else if (isRance02) {
            val encRate = j.optInt("encountRate", 100)
            val noEnc = (GameModifierBridge.getSavedR02LockMask(activity) and GameModifierBridge.LOCK_R02_NO_ENCOUNT) != 0
            val encLabel = if (noEnc) "0%" else "${encRate}%"
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $r02LockCount 项…", "リアルタイムロック · $r02LockCount 項目…", "Live Locks · $r02LockCount…")) { showR02LocksDialog() },
                    OverlayMenuItem("mod_encount", tr("遇敌率调整 · $encLabel…", "エンカウント率 · $encLabel…", "Encounter Rate · $encLabel…")) { showR02EncounterRateDialog() },
                    OverlayMenuItem("mod_cheats", tr("常用作弊与全CG解锁…", "定番チート・CG解放…", "Common Cheats & CG…")) { showR02CommonCheatsDialog() },
                    OverlayMenuItem("mod_resources", tr("金币与因果律…", "所持金・カルマ変更…", "Edit Gold & Karma…")) { showR02EditResourcesDialog() },
                    OverlayMenuItem("mod_chars", tr("角色属性…", "キャラ編集…", "Edit Characters…")) { showR02SelectCharDialog() }
                )
            )
        } else if (isRance03) {
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $r03LockCount 项…", "リアルタイムロック · $r03LockCount 項目…", "Live Locks · $r03LockCount…")) { showR03LocksDialog() },
                    OverlayMenuItem("mod_cheats", tr("常用作弊…", "定番チート…", "Common Cheats…")) { showR03CommonCheatsDialog() },
                    OverlayMenuItem("mod_resources", tr("修改所持金…", "所持金変更…", "Edit Gold…")) { showR03EditGoldDialog() },
                    OverlayMenuItem("mod_chars", tr("角色属性…", "キャラ編集…", "Edit Characters…")) { showR03SelectCharDialog() },
                    OverlayMenuItem("mod_items", tr("自选物品…", "アイテム選択…", "Item Picker…")) { showSrItemsDialog() }
                )
            )
        } else if (isRance08) {
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $r08LockCount 项…", "リアルタイムロック · $r08LockCount 項目…", "Live Locks · $r08LockCount…")) { showR08LocksDialog() },
                    OverlayMenuItem("mod_cheats", tr("常用作弊…", "定番チート…", "Common Cheats…")) { showR08CommonCheatsDialog() },
                    OverlayMenuItem("mod_resources", tr("金钱与声望…", "所持金・名声…", "Gold & Fame…")) { showR08EditResourcesDialog() },
                    OverlayMenuItem("mod_chars", tr("角色属性…", "キャラ編集…", "Edit Characters…")) { showR08SelectCharDialog() }
                )
            )
        } else if (isRance09) {
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $r09LockCount 项…", "リアルタイムロック · $r09LockCount 項目…", "Live Locks · $r09LockCount…")) { showR09LocksDialog() },
                    OverlayMenuItem("mod_cheats", tr("常用作弊…", "定番チート…", "Common Cheats…")) { showR09CommonCheatsDialog() },
                    OverlayMenuItem("mod_resources", tr("金钱与圣魔点…", "所持金・聖魔…", "Gold & Seima…")) { showR09EditResourcesDialog() },
                    OverlayMenuItem("mod_chars", tr("角色属性…", "キャラ編集…", "Edit Characters…")) { showR09SelectCharDialog() }
                )
            )
        } else if (isEscalayer) {
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $escLockCount 项…", "リアルタイムロック · $escLockCount 項目…", "Live Locks · $escLockCount…")) { showEscalayerLocksDialog() },
                    OverlayMenuItem("mod_cheats", tr("属性与战斗修改…", "能力・戦闘チート…", "Stats & Battle Cheats…")) { showEscalayerCheatsDialog(j) }
                )
            )
        } else if (genericSpec != null) {
            if (genericSpec.locks.isNotEmpty()) {
                menuEntries.add(
                    OverlayMenuItem("mod_locks", tr("实时锁定 · $genericLockCount 项…", "リアルタイムロック · $genericLockCount 項目…", "Live Locks · $genericLockCount…")) {
                        showGenericLocksDialog(genericSpec)
                    }
                )
            }
            if (genericSpec.cheats.isNotEmpty()) {
                menuEntries.add(
                    OverlayMenuItem("mod_cheats", tr("常用作弊…", "定番チート…", "Common Cheats…")) { showGenericCheatsDialog(genericSpec) }
                )
            }
            if (!genericSpec.usesStringActions && genericSpec.resources.isNotEmpty()) {
                menuEntries.add(
                    OverlayMenuItem("mod_resources", tr("数值与资源…", "数値・リソース…", "Edit Resources…")) { showGenericResourcesDialog(genericSpec) }
                )
            }
            if (!genericSpec.usesStringActions && genericSpec.charFields.isNotEmpty()) {
                menuEntries.add(
                    OverlayMenuItem("mod_chars", tr("角色属性…", "キャラ編集…", "Edit Characters…")) { showGenericSelectCharDialog(genericSpec) }
                )
            }
            if (genericSpec.id == "evenicle2" || genericSpec.id == "evenicle2rance" || j.optJSONArray("modItems") != null) {
                menuEntries.add(
                    OverlayMenuItem("mod_items", tr("自选物品…", "アイテム選択…", "Item Picker…")) { showSrItemsDialog() }
                )
            }
        }
        val quickSaveIndex = menuEntries.indexOfFirst { it.id == "quicksave" }
        menuEntries.add(
            if (quickSaveIndex >= 0) quickSaveIndex + 1 else menuEntries.size,
            OverlayMenuItem("quick_restart", tr("快速重启游戏…", "ゲームをリスタート…", "Quick Restart Game…")) {
                dialogBuilder()
                    .setTitle(R.string.game_reset_title)
                    .setMessage(R.string.game_reset_message)
                    .setPositiveButton(R.string.ok) { _, _ ->
                        xsAct?.setCtrlSkipLatched(false)
                        GameModifierBridge.restartGame()
                    }
                    .setNegativeButton(R.string.cancel, null)
                    .show()
            }
        )
        menuEntries.add(OverlayMenuItem("quick_close", quickCloseActionLabel, quickCloseAction))
        if (!isLegacySystem3) {
            menuEntries.add(
                OverlayMenuItem("font_scale", tr("字体大小 · $fontPct%…", "文字サイズ · $fontPct%…", "Font Size · $fontPct%…")) { showFontScaleDialog() }
            )
            if (!isSys3x) {
                menuEntries.add(
                    OverlayMenuItem("scrollbar_scale", tr("滚动条 · $sbPct%…", "スクロールバー · $sbPct%…", "Scrollbar · $sbPct%…")) { showScrollbarScaleDialog() }
                )
            }
        }
        val gameRootFile = xsAct?.getCurrentGameRootFile()
        if (gameRootFile != null) {
            val upscalingCfg = GameUpscaling.getConfig(activity, gameRootFile)
            val upscalingLabel = upscalingCfg.shortStatus(activity)
            menuEntries.add(
                OverlayMenuItem("upscaling", tr("画面超分 · $upscalingLabel…", "アップスケーリング · $upscalingLabel…", "Upscaling · $upscalingLabel…")) {
                    showUpscalingDialog(gameRootFile, isLegacySystem3, xsAct)
                }
            )
        }
        val keepScreenOn = GameScreenOn.isEnabled(activity)
        menuEntries.add(
            OverlayMenuItem(
                "keep_screen_on",
                if (keepScreenOn) {
                    tr("屏幕常亮 · 开", "画面点灯 · ON", "Keep Screen On · ON")
                } else {
                    tr("屏幕常亮 · 关", "画面点灯 · OFF", "Keep Screen On · OFF")
                }
            ) { toggleKeepScreenOn() }
        )
        if (isRance10) {
            menuEntries.add(OverlayMenuItem("streamer_mode", streamerItemLabel) { triggerDisableStreamerModeInGame(inGame) })
        }
        menuEntries.add(
            OverlayMenuItem("touch_guide", tr("触屏操作说明…", "タッチ操作ガイド…", "Touch Controls Guide…")) {
                val engine = TouchControlsGuide.resolveEngine(
                    gameDir = if (xsAct != null) null else null,
                    isSystem3x = isSys3x,
                    isLegacySystem3 = xsAct?.isLegacySystem3GameCached() == true
                )
                TouchControlsGuide.showDialog(
                    activity = activity,
                    initialEngine = engine,
                    accentColor = currentGameAccentColor(),
                    onDialogCreated = ::trackDialog
                )
            }
        )
        menuEntries.add(OverlayMenuItem("ai_translate", aiItemLabel, aiItemAction))
        if (showTransparentToggle || aiCfg.overlayTransparent) {
            menuEntries.add(OverlayMenuItem("ai_transparent", transparentItemLabel, transparentItemAction))
        }
        if (showTransparentToggle || aiCfg.overlayLocked) {
            menuEntries.add(OverlayMenuItem("ai_lock", lockItemLabel, lockItemAction))
        }
        menuEntries.add(OverlayMenuItem("screenshot", screenshotActionLabel, screenshotAction))
        menuEntries.add(OverlayMenuItem("screenshot_overlay", screenshotOverlayLabel, screenshotOverlayAction))
        if (!isLegacySystem3) {
            menuEntries.add(
                OverlayMenuItem("ctrl_toggle", ctrlItemLabel) {
                    val nextVisible = !ctrlVisible
                    if (!GameModifierBridge.isCtrlOverlayEnabled(activity) && nextVisible) {
                        GameModifierBridge.setCtrlOverlayEnabled(activity, true)
                    }
                    val applied = if (xsAct != null) {
                        xsAct.setCtrlOverlayVisible(nextVisible)
                        xsAct.isCtrlOverlayCurrentlyVisible()
                    } else {
                        GameModifierBridge.setCtrlOverlayVisible(activity, nextVisible)
                        nextVisible
                    }
                    Toast.makeText(
                        activity,
                        if (applied) tr("已显示 Ctrl 快进键", "Ctrl早送りを表示しました", "Ctrl skip shown")
                        else tr("已隐藏 Ctrl 快进键", "Ctrl早送りを非表示にしました", "Ctrl skip hidden"),
                        Toast.LENGTH_SHORT
                    ).show()
                }
            )
            menuEntries.add(
                OverlayMenuItem("ctrl_edge", ctrlEdgeItemLabel) {
                    val nextEdgeToggle = !ctrlEdgeToggleEnabled
                    GameModifierBridge.setCtrlEdgeToggleEnabled(activity, nextEdgeToggle)
                    Toast.makeText(
                        activity,
                        if (nextEdgeToggle) {
                            tr(
                                "已开启触碰黑边显隐 Ctrl",
                                "黒帯タップでのCtrl切替を有効にしました",
                                "Tap edge to toggle Ctrl enabled"
                            )
                        } else {
                            tr(
                                "已关闭触碰黑边显隐 Ctrl",
                                "黒帯タップでのCtrl切替を無効にしました",
                                "Tap edge to toggle Ctrl disabled"
                            )
                        },
                        Toast.LENGTH_SHORT
                    ).show()
                }
            )
            val curPadProfile = xsAct?.getActiveGamepadProfile() ?: GamepadBridge.loadProfile(activity, null)
            val vpadLabel = if (curPadProfile.virtual.enabled) {
                tr("虚拟手柄 · 开", "仮想パッド · ON", "Virtual Pad · ON")
            } else {
                tr("虚拟手柄 · 关", "仮想パッド · OFF", "Virtual Pad · OFF")
            }
            menuEntries.add(
                OverlayMenuItem("vpad", vpadLabel) {
                    val shown = if (xsAct != null) {
                        xsAct.toggleVirtualGamepadEnabled()
                    } else {
                        val next = curPadProfile.copy(
                            virtual = curPadProfile.virtual.copy(enabled = !curPadProfile.virtual.enabled)
                        )
                        GamepadBridge.saveProfile(activity, next, null, false)
                        GamepadBridge.syncProfileToNative(next)
                        next.virtual.enabled
                    }
                    Toast.makeText(
                        activity,
                        if (shown) tr("虚拟手柄已开启", "仮想パッドON", "Virtual Pad ON")
                        else tr("虚拟手柄已关闭", "仮想パッドOFF", "Virtual Pad OFF"),
                        Toast.LENGTH_SHORT
                    ).show()
                }
            )
            menuEntries.add(
                OverlayMenuItem(
                    "gamepad_sens",
                    tr(
                        "手柄灵敏度 · ${curPadProfile.physical.cursorSpeedPct}%",
                        "パッド感度 · ${curPadProfile.physical.cursorSpeedPct}%",
                        "Gamepad Sensitivity · ${curPadProfile.physical.cursorSpeedPct}%"
                    )
                ) {
                    showGamepadSensitivityDialog(curPadProfile, xsAct)
                }
            )
            // Keep the menu entry so players can learn where to edit, but both
            // branches refuse in-session button/layout changes (settings/hub only).
            menuEntries.add(
                OverlayMenuItem("gamepad_cfg", tr("手柄与按键…", "パッド設定…", "Gamepad…")) {
                    if (xsAct != null) {
                        xsAct.openGamepadConfigDialog()
                    } else {
                        GamepadConfigDialog.show(activity, null, onProfileUpdated = { saved ->
                            GamepadBridge.syncProfileToNative(saved)
                        })
                    }
                }
            )
        }
        if (isRance10) {
            menuEntries.addAll(
                listOf(
                    OverlayMenuItem("mod_cheat_code", tr("作弊码…", "チートコード…", "Cheat Code…")) { showCheatCodeDialog() },
                    OverlayMenuItem("mod_battle", tr("战斗指令…", "戦闘クイック…", "Battle Actions…")) { showBattleQuickDialog() },
                    OverlayMenuItem("mod_boost", tr("一键强化…", "一括強化…", "Quick Boosts…")) { showOneClickBoostDialog() },
                    OverlayMenuItem("mod_resources", tr("资源与回合…", "リソース・ターン…", "Resources & Turn…")) { showEditResourcesDialog(j) },
                    OverlayMenuItem("mod_party", tr("部队与属性…", "部隊・ステータス…", "Party & Stats…")) { showEditPartyDialog(j) },
                    OverlayMenuItem("mod_world", tr("四国与人口…", "四国・人口…", "World & Armies…")) { showEditWorldDialog(j) },
                    OverlayMenuItem("mod_cards", tr("卡牌与角色…", "カード・キャラ…", "Cards & Chars…")) { showEditCardsDialog() }
                )
            )
        }
        menuEntries.add(
            OverlayMenuItem("hide_orb", tr("隐藏悬浮图标", "アイコンを非表示", "Hide Floating Icon")) {
                floatingBtn?.visibility = View.GONE
                Toast.makeText(activity, tr("已隐藏悬浮图标", "非表示にしました", "Hidden"), Toast.LENGTH_SHORT).show()
            }
        )

        showReorderableMenuDialog(
            titleText = titleText,
            defaultEntries = menuEntries
        )
    }

    private data class OverlayMenuItem(
        val id: String,
        val label: String,
        val action: () -> Unit
    ) {
        override fun toString(): String = label
    }

    private fun showReorderableMenuDialog(
        titleText: String,
        defaultEntries: List<OverlayMenuItem>
    ) {
        val ctx = AppSettings.wrapDialogContext(activity)
        val accent = currentGameAccentColor()
        val entries = GameModifierBridge.applyFloatingMenuOrder(
            defaultEntries,
            GameModifierBridge.getFloatingMenuOrder(activity)
        ) { it.id }.toMutableList()

        var reorderMode = false
        var draggingPos = -1
        var hintShown = false

        fun persistCurrentOrder() {
            val merged = GameModifierBridge.mergeFloatingMenuOrder(
                GameModifierBridge.getFloatingMenuOrder(activity),
                entries.map { it.id }
            )
            GameModifierBridge.setFloatingMenuOrder(activity, merged)
        }

        lateinit var adapter: ArrayAdapter<OverlayMenuItem>

        fun moveEntry(from: Int, to: Int): Boolean {
            if (from == to || from !in entries.indices || to !in entries.indices) return false
            val moved = entries.removeAt(from)
            entries.add(to, moved)
            persistCurrentOrder()
            adapter.notifyDataSetChanged()
            return true
        }

        val highlightColor = (accent and 0x00FFFFFF) or 0x24000000
        val textPrimary = UiKit.themeColor(ctx, android.R.attr.textColorPrimary, android.R.color.primary_text_dark)
        val textSecondary = UiKit.themeColor(ctx, android.R.attr.textColorSecondary, android.R.color.secondary_text_dark)

        adapter = object : ArrayAdapter<OverlayMenuItem>(ctx, 0, entries) {
            override fun getView(position: Int, convertView: View?, parent: ViewGroup): View {
                val row = (convertView as? LinearLayout) ?: LinearLayout(ctx).apply {
                    orientation = LinearLayout.HORIZONTAL
                    gravity = Gravity.CENTER_VERTICAL
                    minimumHeight = dp(48)
                    val handle = TextView(ctx).apply {
                        tag = "handle"
                        text = "≡"
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 20f)
                        gravity = Gravity.CENTER
                        layoutParams = LinearLayout.LayoutParams(dp(34), dp(44))
                    }
                    val labelView = TextView(ctx).apply {
                        tag = "label"
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
                        maxLines = 2
                        ellipsize = android.text.TextUtils.TruncateAt.END
                        layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                            topMargin = dp(10)
                            bottomMargin = dp(10)
                        }
                    }
                    val upBtn = TextView(ctx).apply {
                        tag = "up"
                        text = "↑"
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
                        gravity = Gravity.CENTER
                        isFocusable = false
                        isFocusableInTouchMode = false
                        layoutParams = LinearLayout.LayoutParams(dp(36), dp(36)).apply {
                            marginStart = dp(4)
                        }
                    }
                    val downBtn = TextView(ctx).apply {
                        tag = "down"
                        text = "↓"
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
                        gravity = Gravity.CENTER
                        isFocusable = false
                        isFocusableInTouchMode = false
                        layoutParams = LinearLayout.LayoutParams(dp(36), dp(36)).apply {
                            marginStart = dp(4)
                        }
                    }
                    addView(handle)
                    addView(labelView)
                    addView(upBtn)
                    addView(downBtn)
                }

                val item = entries.getOrNull(position) ?: return row
                val handle = row.findViewWithTag<TextView>("handle")
                val labelView = row.findViewWithTag<TextView>("label")
                val upBtn = row.findViewWithTag<TextView>("up")
                val downBtn = row.findViewWithTag<TextView>("down")

                val padH = if (reorderMode) dp(12) else dp(24)
                row.setPadding(padH, 0, padH, 0)
                row.setBackgroundColor(if (reorderMode && position == draggingPos) highlightColor else 0x00000000)

                labelView.text = item.label
                labelView.setTextColor(textPrimary)

                handle.visibility = if (reorderMode) View.VISIBLE else View.GONE
                handle.setTextColor(if (position == draggingPos) accent else textSecondary)
                handle.setOnTouchListener { v, ev ->
                    if (!reorderMode) return@setOnTouchListener false
                    if (ev.actionMasked == MotionEvent.ACTION_DOWN) {
                        draggingPos = position
                        v.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
                        adapter.notifyDataSetChanged()
                        return@setOnTouchListener false
                    }
                    false
                }

                val btnBg = GradientDrawable().apply {
                    shape = GradientDrawable.OVAL
                    setColor((accent and 0x00FFFFFF) or 0x1F000000)
                }
                val canMoveUp = position > 0
                upBtn.visibility = if (reorderMode) View.VISIBLE else View.GONE
                upBtn.setTextColor(accent)
                upBtn.background = btnBg
                upBtn.isEnabled = canMoveUp
                upBtn.alpha = if (canMoveUp) 1.0f else 0.32f
                upBtn.setOnClickListener {
                    if (reorderMode) {
                        draggingPos = -1
                        moveEntry(position, position - 1)
                    }
                }

                val canMoveDown = position < entries.size - 1
                downBtn.visibility = if (reorderMode) View.VISIBLE else View.GONE
                downBtn.setTextColor(accent)
                downBtn.background = btnBg.constantState?.newDrawable()?.mutate() ?: btnBg
                downBtn.isEnabled = canMoveDown
                downBtn.alpha = if (canMoveDown) 1.0f else 0.32f
                downBtn.setOnClickListener {
                    if (reorderMode) {
                        draggingPos = -1
                        moveEntry(position, position + 1)
                    }
                }

                return row
            }
        }

        val dlg = dialogBuilder()
            .setTitle(titleText)
            .setAdapter(adapter, null)
            .setPositiveButton(tr("完成", "完了", "Done"), null)
            .setNeutralButton(tr("恢复默认", "初期順に戻す", "Reset"), null)
            .setNegativeButton(R.string.cancel, null)
            .show()

        fun refreshDialogChrome() {
            dlg.setTitle(
                if (reorderMode) {
                    tr("自定义菜单排序（拖动或点箭头）", "メニュー並替（ドラッグ／矢印）", "Reorder Menu (Drag or Arrows)")
                } else {
                    titleText
                }
            )
            dlg.getButton(AlertDialog.BUTTON_POSITIVE)?.visibility = if (reorderMode) View.VISIBLE else View.GONE
            dlg.getButton(AlertDialog.BUTTON_NEUTRAL)?.visibility = if (reorderMode) View.VISIBLE else View.GONE
        }

        refreshDialogChrome()

        dlg.getButton(AlertDialog.BUTTON_POSITIVE)?.setOnClickListener {
            reorderMode = false
            draggingPos = -1
            refreshDialogChrome()
            adapter.notifyDataSetChanged()
        }
        dlg.setOnKeyListener { _, keyCode, event ->
            if (keyCode == KeyEvent.KEYCODE_BACK && reorderMode) {
                if (event.action == KeyEvent.ACTION_UP) {
                    reorderMode = false
                    draggingPos = -1
                    refreshDialogChrome()
                    adapter.notifyDataSetChanged()
                }
                true
            } else {
                false
            }
        }
        dlg.getButton(AlertDialog.BUTTON_NEUTRAL)?.setOnClickListener {
            GameModifierBridge.clearFloatingMenuOrder(activity)
            entries.clear()
            entries.addAll(defaultEntries)
            draggingPos = -1
            adapter.notifyDataSetChanged()
            Toast.makeText(
                activity,
                tr("已恢复默认排序", "初期順に戻しました", "Reset to default order"),
                Toast.LENGTH_SHORT
            ).show()
        }

        val listView = dlg.listView
        listView?.setOnItemClickListener { _, _, position, _ ->
            if (reorderMode) return@setOnItemClickListener
            val item = entries.getOrNull(position) ?: return@setOnItemClickListener
            dlg.dismiss()
            item.action()
        }
        listView?.setOnItemLongClickListener { _, view, position, _ ->
            if (position !in entries.indices) return@setOnItemLongClickListener false
            val entering = !reorderMode
            reorderMode = true
            draggingPos = position
            listView.requestDisallowInterceptTouchEvent(true)
            view?.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
            refreshDialogChrome()
            adapter.notifyDataSetChanged()
            if (entering && !hintShown) {
                hintShown = true
                Toast.makeText(
                    activity,
                    tr("已进入排序模式：上下拖动或点击箭头调整顺序", "並替モード：ドラッグまたは矢印で移動", "Reorder mode: drag or tap arrows"),
                    Toast.LENGTH_SHORT
                ).show()
            }
            true
        }
        listView?.setOnTouchListener { _, ev ->
            if (draggingPos < 0) return@setOnTouchListener false
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    listView.requestDisallowInterceptTouchEvent(true)
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    val x = ev.x.toInt().coerceIn(0, maxOf(0, listView.width - 1))
                    val y = ev.y.toInt().coerceIn(0, maxOf(0, listView.height - 1))
                    val target = listView.pointToPosition(x, y)
                    if (target != AdapterView.INVALID_POSITION && target != draggingPos && target in entries.indices) {
                        if (moveEntry(draggingPos, target)) {
                            draggingPos = target
                        }
                    }
                    val edgeZone = dp(36)
                    if (ev.y < edgeZone) {
                        listView.smoothScrollBy(-dp(18), 60)
                    } else if (ev.y > listView.height - edgeZone) {
                        listView.smoothScrollBy(dp(18), 60)
                    }
                    true
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    listView.requestDisallowInterceptTouchEvent(false)
                    draggingPos = -1
                    adapter.notifyDataSetChanged()
                    true
                }
                else -> false
            }
        }
    }

    private fun toggleKeepScreenOn() {
        val saved = DeveloperConfig.update(activity) { current -> current.copy(keepScreenOn = !current.keepScreenOn) }
        (activity as? XSystem4Activity)?.let { GameScreenOn.apply(it.window, saved.keepScreenOn) }
        Toast.makeText(
            activity,
            if (saved.keepScreenOn) {
                tr("已开启屏幕常亮", "画面を常時点灯にしました", "Screen will stay on")
            } else {
                tr("已关闭屏幕常亮", "画面の常時点灯をオフにしました", "Screen may turn off")
            },
            Toast.LENGTH_SHORT
        ).show()
    }

    private fun showGamepadSensitivityDialog(initialProfile: GamepadProfile, xsAct: XSystem4Activity?) {
        val ctx = AppSettings.wrapDialogContext(activity)
        val density = ctx.resources.displayMetrics.density
        fun dp(v: Int): Int = (v * density).toInt()

        var speedPct = initialProfile.physical.cursorSpeedPct.coerceIn(
            GamepadBridge.CURSOR_SPEED_PCT_MIN,
            GamepadBridge.CURSOR_SPEED_PCT_MAX
        )
        var deadzonePct = initialProfile.physical.deadzonePct.coerceIn(
            GamepadBridge.DEADZONE_PCT_MIN,
            GamepadBridge.DEADZONE_PCT_MAX
        )

        fun syncNativeOnly() {
            val base = xsAct?.getActiveGamepadProfile() ?: initialProfile
            val preview = base.copy(
                physical = base.physical.copy(
                    cursorSpeedPct = speedPct,
                    deadzonePct = deadzonePct
                )
            )
            GamepadBridge.syncProfileToNative(preview)
        }

        fun persistAndApply() {
            if (xsAct != null) {
                xsAct.updateGamepadSensitivity(speedPct, deadzonePct)
            } else {
                val next = initialProfile.copy(
                    physical = initialProfile.physical.copy(
                        cursorSpeedPct = speedPct,
                        deadzonePct = deadzonePct
                    )
                )
                GamepadBridge.saveProfile(activity, next, null, false)
                GamepadBridge.syncProfileToNative(next)
            }
        }

        val container = android.widget.LinearLayout(ctx).apply {
            orientation = android.widget.LinearLayout.VERTICAL
            setPadding(dp(20), dp(14), dp(20), dp(8))
        }

        val speedHeader = android.widget.TextView(ctx).apply {
            textSize = 14f
            setTextColor(ctx.getColor(R.color.ui_text_primary))
            text = "${tr("手柄灵敏度", "パッド感度", "Sensitivity")}: ${speedPct}%"
        }
        val speedSeek = android.widget.SeekBar(ctx).apply {
            max = GamepadBridge.CURSOR_SPEED_PCT_MAX - GamepadBridge.CURSOR_SPEED_PCT_MIN
            progress = speedPct - GamepadBridge.CURSOR_SPEED_PCT_MIN
            setOnSeekBarChangeListener(object : android.widget.SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: android.widget.SeekBar?, p: Int, fromUser: Boolean) {
                    speedPct = (p + GamepadBridge.CURSOR_SPEED_PCT_MIN).coerceIn(
                        GamepadBridge.CURSOR_SPEED_PCT_MIN,
                        GamepadBridge.CURSOR_SPEED_PCT_MAX
                    )
                    speedHeader.text = "${tr("手柄灵敏度", "パッド感度", "Sensitivity")}: ${speedPct}%"
                    if (fromUser) syncNativeOnly()
                }
                override fun onStartTrackingTouch(sb: android.widget.SeekBar?) {}
                override fun onStopTrackingTouch(sb: android.widget.SeekBar?) {
                    persistAndApply()
                }
            })
        }

        val dzHeader = android.widget.TextView(ctx).apply {
            textSize = 14f
            setTextColor(ctx.getColor(R.color.ui_text_primary))
            setPadding(0, dp(12), 0, 0)
            text = "${tr("摇杆死区", "デッドゾーン", "Deadzone")}: ${deadzonePct}%"
        }
        val dzSeek = android.widget.SeekBar(ctx).apply {
            max = GamepadBridge.DEADZONE_PCT_MAX - GamepadBridge.DEADZONE_PCT_MIN
            progress = deadzonePct - GamepadBridge.DEADZONE_PCT_MIN
            setOnSeekBarChangeListener(object : android.widget.SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: android.widget.SeekBar?, p: Int, fromUser: Boolean) {
                    deadzonePct = (p + GamepadBridge.DEADZONE_PCT_MIN).coerceIn(
                        GamepadBridge.DEADZONE_PCT_MIN,
                        GamepadBridge.DEADZONE_PCT_MAX
                    )
                    dzHeader.text = "${tr("摇杆死区", "デッドゾーン", "Deadzone")}: ${deadzonePct}%"
                    if (fromUser) syncNativeOnly()
                }
                override fun onStartTrackingTouch(sb: android.widget.SeekBar?) {}
                override fun onStopTrackingTouch(sb: android.widget.SeekBar?) {
                    persistAndApply()
                }
            })
        }

        container.addView(speedHeader)
        container.addView(speedSeek)
        container.addView(dzHeader)
        container.addView(dzSeek)

        dialogBuilder()
            .setTitle(tr("手柄灵敏度", "パッド感度", "Gamepad Sensitivity"))
            .setView(container)
            .setNeutralButton(tr("默认 (100%)", "初期値 (100%)", "Default (100%)")) { _, _ ->
                speedPct = 100
                deadzonePct = 18
                persistAndApply()
            }
            .setPositiveButton(android.R.string.ok) { _, _ ->
                persistAndApply()
            }
            .show()
    }

    private fun showGenericLocksDialog(spec: GenericModifierSpec) {
        var mask = GameModifierBridge.getSavedGenericLockMask(activity, spec.id)
        val labels = spec.locks.map { it.label.resolve(isZh, isJa) }.toTypedArray()
        val checked = BooleanArray(spec.locks.size) { idx -> (mask and spec.locks[idx].bit) != 0 }
        dialogBuilder()
            .setTitle("${spec.name.resolve(isZh, isJa)} · ${tr("实时锁定", "リアルタイムロック", "Live Locks")}")
            .setMultiChoiceItems(labels, checked) { _, which, isChecked ->
                val bit = spec.locks[which].bit
                mask = if (isChecked) (mask or bit) else (mask and bit.inv())
            }
            .setPositiveButton(R.string.ok) { _, _ ->
                GameModifierBridge.setSavedGenericLockMask(activity, spec.id, mask, spec.usesStringActions)
                Toast.makeText(activity, tr("已更新锁定项", "ロックを更新しました", "Locks updated"), Toast.LENGTH_SHORT).show()
            }
            .setNeutralButton(tr("全部关闭", "全解除", "Clear All")) { _, _ ->
                GameModifierBridge.setSavedGenericLockMask(activity, spec.id, 0, spec.usesStringActions)
                Toast.makeText(activity, tr("已关闭全部锁定", "全解除しました", "All locks cleared"), Toast.LENGTH_SHORT).show()
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showGenericCheatsDialog(spec: GenericModifierSpec) {
        val j = readLiveJson()
        if (!spec.usesStringActions && !j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Please enter game first"), Toast.LENGTH_SHORT).show()
            return
        }
        if (spec.usesStringActions && j.optString("game") == "system3") {
            Toast.makeText(
                activity,
                tr("尚未识别游戏变量表，请进入游戏后再试", "ゲーム変数を認識できませんでした。ゲーム開始後に再試行してください", "Game variables not recognized yet; enter game and retry"),
                Toast.LENGTH_SHORT
            ).show()
            return
        }
        val labels = spec.cheats.map { it.label.resolve(isZh, isJa) }.toTypedArray()
        dialogBuilder()
            .setTitle("${spec.name.resolve(isZh, isJa)} · ${tr("常用作弊", "定番チート", "Common Cheats")}")
            .setItems(labels) { _, which ->
                val item = spec.cheats[which]
                val execute: () -> Unit = {
                    try {
                        val payload = item.s35Action ?: item.toJsonString()
                        GameModifierBridge.nativeApplyLiveAction(payload)
                        Toast.makeText(activity, tr("已应用修改", "適用しました", "Applied"), Toast.LENGTH_SHORT).show()
                    } catch (t: Throwable) {
                        android.util.Log.w("FloatingModifierOverlay", "apply generic cheat failed", t)
                    }
                }
                if (item.highRisk) {
                    confirmHighRiskAction(labels[which], onConfirm = execute)
                } else {
                    execute()
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showGenericResourcesDialog(spec: GenericModifierSpec) {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Please enter game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val fields = spec.resources.map { f ->
            Triple(f.key, f.label.resolve(isZh, isJa), j.optInt(f.key, 0))
        }
        showNumberInputDialog("${spec.name.resolve(isZh, isJa)} · ${tr("数值与资源", "数値・リソース", "Resources")}", fields)
    }

    private fun showGenericSelectCharDialog(spec: GenericModifierSpec) {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Please enter game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val arr = j.optJSONArray("exCharacters")
        if (arr == null || arr.length() == 0) {
            Toast.makeText(activity, tr("暂无可编辑角色", "編集可能なキャラがいません", "No editable characters yet"), Toast.LENGTH_SHORT).show()
            return
        }
        val entries = mutableListOf<Pair<String, Int>>()
        val charObjs = HashMap<Int, JSONObject>()
        entries.add(tr("全体角色（批量修改）", "全キャラ一括編集", "All Characters (Batch)") to -1)
        for (i in 0 until arr.length()) {
            val c = arr.optJSONObject(i) ?: continue
            val idx = c.optInt("index", -1)
            if (idx < 0) continue
            charObjs[idx] = c
            val nm = c.optString("name", "#$idx").ifBlank { "#$idx" }
            val lv = if (c.has("lv")) " Lv${c.optInt("lv")}" else ""
            val hp = if (c.has("hpMax")) " HP ${c.optInt("hp")}/${c.optInt("hpMax")}" else if (c.has("hp")) " HP ${c.optInt("hp")}" else ""
            entries.add("$nm$lv$hp" to idx)
        }
        dialogBuilder()
            .setTitle("${spec.name.resolve(isZh, isJa)} · ${tr("选择角色", "キャラ選択", "Select Character")}")
            .setItems(entries.map { it.first }.toTypedArray()) { _, which ->
                val (label, targetIdx) = entries[which]
                showGenericEditCharDialog(spec, targetIdx, label, charObjs[targetIdx])
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showGenericEditCharDialog(
        spec: GenericModifierSpec,
        targetIdx: Int,
        label: String,
        charObj: JSONObject?
    ) {
        val isBatch = targetIdx < 0
        val fields = spec.charFields.map { f ->
            Triple(f.key, f.label.resolve(isZh, isJa), charObj?.optInt(f.key, 0) ?: 0)
        }
        val neutralLabel = if (spec.charBoost.isNotEmpty()) tr("一键强化", "一括強化", "Boost") else null
        val boostAction: (() -> Unit)? = if (spec.charBoost.isNotEmpty()) {
            {
                confirmHighRiskAction("$label · $neutralLabel") {
                    val ce = JSONObject().put("target", targetIdx)
                    spec.charBoost.forEach { (k, v) -> ce.put(k, v) }
                    sendAction(JSONObject().put("exCharEdit", ce), tr("已强化角色属性", "強化しました", "Character boosted"))
                }
            }
        } else null
        showDohnaFormDialog(
            title = label,
            summary = null,
            fields = fields,
            prefillValues = !isBatch,
            neutralActionLabel = neutralLabel,
            onNeutralAction = boostAction
        ) { edited ->
            if (edited.isEmpty()) return@showDohnaFormDialog
            val ce = JSONObject().put("target", targetIdx)
            edited.forEach { (k, v) -> ce.put(k, v) }
            val apply = {
                sendAction(JSONObject().put("exCharEdit", ce), tr("角色属性已更新", "更新しました", "Updated"))
            }
            if (isBatch) {
                confirmHighRiskAction(label, onConfirm = apply)
            } else {
                apply()
            }
        }
    }

    private fun showEscalayerLocksDialog() {
        val lockDefs = listOf(
            GameModifierBridge.LOCK_ESC_HP_FULL to tr("锁定满 HP", "HP最大ロック", "Lock Full HP"),
            GameModifierBridge.LOCK_ESC_LIBIDO_MAX to tr("锁定满 Libido (必杀槽)", "リビドー最大ロック", "Lock Max Libido"),
            GameModifierBridge.LOCK_ESC_ONEHIT to tr("战斗敌方 1 血秒杀", "敵HP1・一撃撃破", "Enemy 1 HP"),
            GameModifierBridge.LOCK_ESC_LOVE_MAX to tr("锁定高爱情度", "愛情度維持", "Keep High Love")
        )
        var mask = GameModifierBridge.getSavedEscLockMask(activity)
        val labels = lockDefs.map { it.second }.toTypedArray()
        val checked = BooleanArray(lockDefs.size) { idx -> (mask and lockDefs[idx].first) != 0 }
        dialogBuilder()
            .setTitle(tr("超昂天使 · 实时锁定", "エスカレイヤー · ロック", "Escalayer · Live Locks"))
            .setMultiChoiceItems(labels, checked) { _, which, isChecked ->
                val bit = lockDefs[which].first
                mask = if (isChecked) (mask or bit) else (mask and bit.inv())
            }
            .setPositiveButton(R.string.ok) { _, _ ->
                GameModifierBridge.setSavedEscLockMask(activity, mask)
                Toast.makeText(activity, tr("已更新锁定项", "ロックを更新しました", "Locks updated"), Toast.LENGTH_SHORT).show()
            }
            .setNeutralButton(tr("全部关闭", "全解除", "Clear All")) { _, _ ->
                GameModifierBridge.setSavedEscLockMask(activity, 0)
                Toast.makeText(activity, tr("已关闭全部锁定", "全解除しました", "All locks cleared"), Toast.LENGTH_SHORT).show()
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showEscalayerCheatsDialog(liveJson: JSONObject) {
        val hp = liveJson.optInt("hp", 0)
        val hpMax = liveJson.optInt("hpMax", 0)
        val atk = liveJson.optInt("atk", 0)
        val def = liveJson.optInt("def", 0)
        val rsp = liveJson.optInt("rsp", 0)
        val d2 = liveJson.optInt("d2", 0)
        val love = liveJson.optInt("love", 0)
        val peace = liveJson.optInt("peace", 0)
        val eHp = liveJson.optInt("enemyHp", 0)
        val actions = listOf(
            tr("恢复满 HP ($hp/$hpMax)", "HP全回復 ($hp/$hpMax)", "Full HP ($hp/$hpMax)") to "esc_heal",
            tr("Libido 能量全满", "リビドー全快", "Max Libido") to "esc_libido_max",
            tr("当前敌人 1 HP (当前:$eHp)", "敵HPを1にする (現在:$eHp)", "Enemy HP = 1 (now:$eHp)") to "esc_enemy_onehit",
            tr("全能力大幅强化 (攻:$atk 防:$def 敏:$rsp)", "全ステータス強化", "Boost All Stats") to "esc_stats_boost",
            tr("攻击力 +100 (当前:$atk)", "攻撃力 +100 (現在:$atk)", "ATK +100 (now:$atk)") to "esc_atk_add=100",
            tr("防御力 +100 (当前:$def)", "防御力 +100 (現在:$def)", "DEF +100 (now:$def)") to "esc_def_add=100",
            tr("反应速度 +50 (当前:$rsp)", "反応力 +50 (現在:$rsp)", "RSP +50 (now:$rsp)") to "esc_rsp_add=50",
            tr("补满 D2 能量 (当前:$d2)", "D2全回復 (現在:$d2)", "Refill D2 Energy (now:$d2)") to "esc_d2_max",
            tr("和平度满 100 (当前:$peace)", "ピース100 (現在:$peace)", "Peace = 100 (now:$peace)") to "esc_peace_100",
            tr("爱情/调教强化 (爱:$love)", "愛情・調教強化", "Boost Love/Training") to "esc_love_max",
            tr("解锁鉴赏模式 / 通关标记", "おまけ/回想フラグ解放", "Unlock Gallery Flag") to "esc_unlock_gallery"
        )
        if (liveJson.optString("game") == "system3") {
            Toast.makeText(
                activity,
                tr("尚未识别游戏变量表，请进入游戏后再试", "ゲーム変数を認識できませんでした。ゲーム開始後に再試行してください", "Game variables not recognized yet; enter game and retry"),
                Toast.LENGTH_SHORT
            ).show()
            return
        }
        dialogBuilder()
            .setTitle(tr("超昂天使 · 修改选项", "エスカレイヤー · 改造", "Escalayer · Cheats"))
            .setItems(actions.map { it.first }.toTypedArray()) { _, which ->
                val (label, cmd) = actions[which]
                val execute: () -> Unit = {
                    try {
                        GameModifierBridge.nativeApplyLiveAction(cmd)
                        Toast.makeText(activity, tr("已应用修改", "適用しました", "Applied"), Toast.LENGTH_SHORT).show()
                    } catch (t: Throwable) {
                        android.util.Log.w("FloatingModifierOverlay", "apply escalayer cheat failed", t)
                    }
                }
                val isGlobalUnlock = cmd == "esc_unlock_gallery"
                val isHighRisk = isGlobalUnlock ||
                    cmd == "esc_stats_boost" ||
                    cmd == "esc_peace_100" ||
                    cmd == "esc_love_max"
                if (isHighRisk) {
                    confirmHighRiskAction(label, isGlobalSave = isGlobalUnlock, onConfirm = execute)
                } else {
                    execute()
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showLocksDialog() {
        val lockDefs = listOf(
            GameModifierBridge.LOCK_PARTY_MAX_HP to tr("锁定我方满生命", "味方HP最大ロック", "Lock Party Max HP"),
            GameModifierBridge.LOCK_INFINITE_AP to tr("锁定无限AP", "AP 99ロック", "Lock Infinite AP"),
            GameModifierBridge.LOCK_BATTLE_COMBO to tr("锁定999连击加成", "999コンボロック", "Lock 999 Combo"),
            GameModifierBridge.LOCK_BATTLE_ROUND_1 to tr("锁定战斗回合为1", "戦闘ラウンド1固定", "Lock Round to 1"),
            GameModifierBridge.LOCK_ONE_HIT_KILL to tr("敌方1血秒杀", "敵HP1・一撃撃破", "One-Hit Kill"),
            GameModifierBridge.LOCK_ENEMY_ZERO_ATK to tr("敌方0攻击0防御", "敵の攻防0化", "Enemy 0 ATK/DEF"),
            GameModifierBridge.LOCK_LEADER_BOOST_CRIT to tr("全员蓄力必暴连击", "全員ブースト・必殺", "All Leaders Boost & Crit"),
            GameModifierBridge.LOCK_INFINITE_SKILL_USE to tr("技能无限使用次数", "スキル回数無限", "Infinite Skill Uses"),
            GameModifierBridge.LOCK_INFINITE_ZIPPO to tr("无限悔棋打火机", "やり直しジッポ無限", "Infinite Retry Zippo"),
            GameModifierBridge.LOCK_MAX_RESOURCES to tr("资源不低于999", "チケット・勲章999維持", "Keep Resources >= 999"),
            GameModifierBridge.LOCK_TREASURE_100 to tr("宝箱100%掉落", "宝箱100%ドロップ", "100% Treasure Drop")
        )
        var mask = GameModifierBridge.getSavedLockMask(activity) and GameModifierBridge.LOCK_DISABLE_STREAMER_MODE.inv()
        val labels = lockDefs.map { it.second }.toTypedArray()
        val checked = BooleanArray(lockDefs.size) { idx -> (mask and lockDefs[idx].first) != 0 }

        dialogBuilder()
            .setTitle(tr("实时锁定", "リアルタイムロック", "Live Locks"))
            .setMultiChoiceItems(labels, checked) { _, which, isChecked ->
                val bit = lockDefs[which].first
                mask = if (isChecked) (mask or bit) else (mask and bit.inv())
            }
            .setPositiveButton(R.string.ok) { _, _ ->
                GameModifierBridge.setLiveLocksOnlyMask(activity, mask)
                Toast.makeText(activity, tr("已更新锁定项", "ロックを更新しました", "Locks updated"), Toast.LENGTH_SHORT).show()
            }
            .setNeutralButton(tr("全部关闭", "全解除", "Clear All")) { _, _ ->
                GameModifierBridge.setLiveLocksOnlyMask(activity, 0)
                Toast.makeText(activity, tr("已关闭全部锁定", "全解除しました", "All locks cleared"), Toast.LENGTH_SHORT).show()
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showCheatCodeDialog(prefill: String = lastCheatCode) {
        val uiCtx = AppSettings.wrapDialogContext(activity)
        val container = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
            setPaddingRelative(dp(24), dp(10), dp(20), dp(4))
        }
        val et = EditText(uiCtx).apply {
            inputType = InputType.TYPE_CLASS_TEXT
            hint = tr("如 whosyourdaddy / 打败哈尼王 / 餐券10", "例: whosyourdaddy", "e.g. whosyourdaddy")
            setSingleLine(true)
            textSize = 15f
            setTextColor(uiCtx.getColor(R.color.ui_text_primary))
            setHintTextColor(uiCtx.getColor(R.color.ui_text_tertiary))
            setText(prefill)
            setSelection(text.length)
        }
        container.addView(et)

        dialogBuilder()
            .setTitle(tr("作弊码", "チートコード", "Cheat Code"))
            .setView(container)
            .setPositiveButton(tr("执行", "実行", "Apply")) { _, _ ->
                val code = et.text.toString().trim().trim('"', '“', '”')
                if (code.isEmpty()) {
                    Toast.makeText(
                        activity,
                        tr("请输入作弊码", "コードを入力してください", "Please enter a cheat code"),
                        Toast.LENGTH_SHORT
                    ).show()
                } else {
                    lastCheatCode = code
                    if (code == "关闭主播模式" || code == "灌注Eins陈谢谢喵" || code == "关注Eins陈谢谢喵") {
                        triggerDisableStreamerModeInGame(readLiveJson().optBoolean("inGame", false))
                    } else if (code == "开启主播模式") {
                        GameModifierBridge.setDisableStreamerModeEnabled(activity, false)
                        sendAction(
                            JSONObject().put("streamerMode", 1),
                            tr("已开启主播模式", "配信者モードをONにしました", "Streamer mode enabled")
                        )
                    } else {
                        sendAction(
                            JSONObject().put("cheatCode", code),
                            null
                        )
                    }
                }
            }
            .setNeutralButton(tr("常用作弊码…", "定型コード…", "Presets…")) { _, _ ->
                showCheatCodePresetsDialog()
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showCheatCodePresetsDialog() {
        val presets = listOf(
            "灌注Eins陈谢谢喵" to tr("关闭主播模式 · 灌注Eins陈谢谢喵", "配信者モード解除 · 灌注Eins陈谢谢喵", "Disable Streamer Mode · 灌注Eins陈谢谢喵"),
            "界徐盛" to tr("解禁全部作弊码限制 · 界徐盛", "全チート制限解除 · 界徐盛", "Unlock All Cheat Restrictions · 界徐盛"),
            "whosyourdaddy" to tr("击杀当前敌人 · whosyourdaddy", "敵を即撃破 · whosyourdaddy", "Kill Enemy · whosyourdaddy"),
            "血量全满" to tr("战斗中我方血量全满", "戦闘中の味方HP全回復", "Full Party HP in Battle"),
            "重开" to tr("重新开始当前战斗", "現在の戦闘をやり直す", "Restart Battle"),
            "打败哈尼王" to tr("开启兰斯世界模式 · 打败哈尼王", "ランスワールド解放", "Unlock Rance World · 打败哈尼王"),
            "111" to tr("遗物图鉴全展示 · 111", "遺物図鑑全表示 · 111", "Show All Relics · 111"),
            "panzer" to tr("获得游戏管理者卡牌 · panzer", "ゲーム管理者獲得 · panzer", "Get Game Admin Card · panzer"),
            "餐券10" to tr("增加10张餐券 · 餐券10", "食券+10 · 餐券10", "Add 10 Food Tickets · 餐券10"),
            "部队点数up10" to tr("增加10点部队点数 · 部队点数up10", "部隊P+10 · 部队点数up10", "Add 10 Party Points · 部队点数up10"),
            "exp道具" to tr("获得1个EXP道具 · exp道具", "EXPアイテム獲得", "Get 1 EXP Item · exp道具"),
            "难度up4" to tr("难度+4 · 难度up4", "難易度+4 · 难度up4", "Difficulty +4 · 难度up4"),
            "4000flag200" to tr("等级上限额外+200 · 4000flag200", "Lv上限+200 · 4000flag200", "Level Cap +200 · 4000flag200"),
            "1505flag1" to tr("开启装备解封模式 · 1505flag1", "装備解放モードON · 1505flag1", "Unlock Equipment Mode · 1505flag1"),
            "1522flag1" to tr("重置任务技能状态 · 1522flag1", "クエストスキル回数リセット", "Reset Quest Skills · 1522flag1"),
            "2222flag0" to tr("清空敌方盾与复生 · 2222flag0", "敵の盾・蘇生解除 · 2222flag0", "Clear Enemy Shield/Revive · 2222flag0"),
            "2233flag0" to tr("清空敌方自动恢复次数 · 2233flag0", "敵の自動回復解除 · 2233flag0", "Clear Enemy Auto-Heal · 2233flag0"),
            "Lv42 兰斯卡牌追加" to tr("追加指定卡牌模板 · Lv42 兰斯卡牌追加", "指定カード追加テンプレート", "Add Card Template · Lv42 兰斯卡牌追加"),
            "技能识别" to tr("识别正中间角色技能编号", "中央キャラのスキルID確認", "Identify Center Leader Skills"),
            "装备识别" to tr("识别当前武器与防具代码", "現在装備のID確認", "Identify Current Equipment IDs"),
            "梗概关闭" to tr("关闭梗概模式", "ダイジェストモードOFF", "Disable Summary Mode")
        )
        val labels = presets.map { it.second }.toTypedArray()
        dialogBuilder()
            .setTitle(tr("选择常用作弊码", "定型チートコード選択", "Cheat Code Presets"))
            .setItems(labels) { _, which ->
                val chosen = presets[which].first
                lastCheatCode = chosen
                showCheatCodeDialog(chosen)
            }
            .setNegativeButton(R.string.cancel) { _, _ ->
                showCheatCodeDialog()
            }
            .show()
    }

    private fun showBattleQuickDialog() {
        val items = arrayOf(
            tr("敌方HP设为1", "敵HPを1にする", "Set Enemy HP = 1"),
            tr("废除敌方攻击与防御", "敵の攻防を0にする", "Set Enemy ATK/DEF = 0"),
            tr("我方生命回满", "味方HP全回復", "Refill Party HP"),
            tr("AP设为99 + 连击999 + 回合1", "AP99＋999コンボ＋R1", "AP 99 + Combo 999 + Round 1"),
            tr("全员蓄力必暴 + 重置技能次数", "全員ブースト＋スキル回数回復", "Boost Leaders & Reset Skills"),
            tr("宝箱100%掉落", "宝箱100%ドロップ化", "100% Treasure Drop")
        )
        dialogBuilder()
            .setTitle(tr("战斗指令", "戦闘クイック", "Battle Actions"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendAction(JSONObject().put("killEnemy", true), tr("敌方HP已设为1", "敵HPを1にしました", "Enemy HP = 1"))
                    1 -> sendAction(JSONObject().put("weakenEnemy", true), tr("敌方攻防已清零", "敵攻防を0にしました", "Enemy weakened"))
                    2 -> sendAction(JSONObject().put("refillPartyHp", true), tr("我方生命已回满", "HP全回復しました", "HP refilled"))
                    3 -> sendAction(
                        JSONObject().put("battleAp", 99).put("battleCombo", 999).put("battleRound", 1),
                        tr("已设AP=99、连击=999、回合=1", "AP99・999コンボに設定", "AP=99, Combo=999, Round=1")
                    )
                    4 -> sendAction(
                        JSONObject().put("cureAndBoostLeaders", true),
                        tr("全员已蓄力必暴并重置技能", "全員強化・スキル回復完了", "Leaders boosted")
                    )
                    5 -> confirmHighRiskAction(items[5]) {
                        GameModifierBridge.enableLiveLockBit(activity, GameModifierBridge.LOCK_TREASURE_100)
                        sendAction(
                            GameModifierBridge.createTreasure100ActionJson(),
                            tr("已锁定宝箱100%掉落", "宝箱100%ドロップをロック", "100% Treasure Drop locked")
                        )
                    }
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showOneClickBoostDialog() {
        val items = arrayOf(
            tr("一键满资源与经验装备", "全リソース・経験値・装備★最大", "Max Resources, EXP & Item Star"),
            tr("一键宝箱100%掉落", "宝箱100%ドロップ化", "100% Treasure Drop"),
            tr("一键部队满血与全属性+999%", "部隊HP99万＋全ステータス+999%", "Max Party HP & +999% Multipliers"),
            tr("一键全卡牌99叠卡 + 全角色5星", "全カード99枚＋全キャラ★5", "All Cards x99 & All Chars 5★"),
            tr("一键四国满兵力 + 人类零伤亡", "四国兵力最大＋人類被害ゼロ", "Max Armies & Zero Casualties"),
            tr("一键关闭主播模式", "配信者モード解除", "Disable Streamer Mode"),
            tr("打开MOD内置作弊器", "MOD内蔵チートを開く", "Open MOD Cheat Console")
        )
        dialogBuilder()
            .setTitle(tr("一键强化", "一括強化", "Quick Boosts"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> confirmHighRiskAction(items[0]) {
                        sendAction(
                            JSONObject().apply {
                                put("difficulty", 0)
                                put("foodTicket", 999)
                                put("honor", 999)
                                put("friendPoint", 999)
                                put("totalExp", 99999999)
                                put("partyRank", 999)
                                put("treasureNotGetCount", 99)
                                put("itemStar", 99)
                                put("isUsedHannyZippo", 0)
                                put("hannyZippo", 99)
                                put("partyBonusMaxPoint", 99)
                            },
                            tr("已生效：满资源与满经验", "全リソース最大を適用", "Max resources applied")
                        )
                    }
                    1 -> confirmHighRiskAction(items[1]) {
                        GameModifierBridge.enableLiveLockBit(activity, GameModifierBridge.LOCK_TREASURE_100)
                        sendAction(
                            GameModifierBridge.createTreasure100ActionJson(),
                            tr("已锁定：宝箱100%掉落", "宝箱100%ドロップをロック", "Locked: 100% Treasure Drop")
                        )
                    }
                    2 -> confirmHighRiskAction(items[2]) {
                        sendAction(
                            JSONObject().apply {
                                put("partyHp", 999999)
                                put("partyMaxHp", 999999)
                                put("partyAvailCount", 9)
                                put("partyIsFixStatus", 1)
                                put("partyAtk", 99999)
                                put("allStatusPer", 999)
                            },
                            tr("已生效：部队满血与全属性+999%", "部隊強化を適用", "Party boosted")
                        )
                    }
                    3 -> confirmHighRiskAction(items[3]) {
                        sendAction(
                            JSONObject().apply {
                                put("setCardCount", 99)
                                put("cardAtkBonus", 999)
                                put("cardHpBonus", 999)
                                put("setCharStar", 5)
                                put("setCharExp", 999999)
                            },
                            tr("已生效：全卡牌99叠卡与全员5星", "全カード99枚・★5を適用", "Cards & chars maxed")
                        )
                    }
                    4 -> confirmHighRiskAction(items[4]) {
                        sendAction(
                            JSONObject().apply {
                                put("humanCount", 350000)
                                put("humanDead", 0)
                                put("humanAlivePer", 100)
                                put("humanDeadPer", 0)
                                put("curseTurn", 0)
                                put("rareLuck", 999)
                                put("seaPlayerArmy", 99999)
                                put("seaEnemyArmy", 0)
                                put("leazasState", 0)
                                put("helmanState", 0)
                                put("zethState", 0)
                                put("freeCitiesState", 0)
                                put("leazasPArmy", 99999)
                                put("helmanPArmy", 99999)
                                put("zethPArmy", 99999)
                                put("freeCitiesPArmy", 99999)
                                put("leazasEArmy", 100)
                                put("helmanEArmy", 100)
                                put("zethEArmy", 100)
                                put("freeCitiesEArmy", 100)
                                put("subRemnant", 99999)
                                put("subDwarf", 99999)
                                put("subGeneral", 99999)
                                put("subHanny", 99999)
                            },
                            tr("已生效：四国满兵力与人类零伤亡", "四国兵力最大を適用", "World & armies maxed")
                        )
                    }
                    5 -> triggerDisableStreamerModeInGame(readLiveJson().optBoolean("inGame", false))
                    6 -> sendAction(
                        JSONObject().put("triggerKey0", true),
                        tr("已发送按键0", "キー0を送信しました", "Sent Key 0")
                    )
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showEditResourcesDialog(j: JSONObject) {
        val fields = listOf(
            Triple("turn", tr("当前回合", "現在ターン", "Turn"), j.optInt("turn", 1)),
            Triple("difficulty", tr("难度 0~10", "難易度 0~10", "Difficulty 0~10"), j.optInt("difficulty", 1)),
            Triple("foodTicket", tr("食券数量", "食券", "Food Tickets"), j.optInt("foodTicket", 0)),
            Triple("honor", tr("勋章数量", "勲章", "Medals"), j.optInt("honor", 0)),
            Triple("friendPoint", tr("友情点数", "友好ポイント", "Friend Points"), j.optInt("friendPoint", 0)),
            Triple("totalExp", tr("累计经验值", "累計経験値", "Total EXP"), j.optInt("totalExp", 0)),
            Triple("partyRank", tr("部队等级", "部隊ランク", "Party Rank"), j.optInt("partyRank", 1)),
            Triple("itemStar", tr("装备星级加成", "装備★加算", "Item Star"), j.optInt("itemStar", 0)),
            Triple("hannyZippo", tr("悔棋打火机次数", "ジッポ回数", "Zippo Count"), j.optInt("hannyZippo", 0))
        )
        showNumberInputDialog(tr("修改资源与回合", "リソース・ターン", "Edit Resources"), fields)
    }

    private fun showEditPartyDialog(j: JSONObject) {
        val fields = listOf(
            Triple("partyHp", tr("部队当前生命", "現在HP", "Party HP"), j.optInt("partyHp", 1000)),
            Triple("partyMaxHp", tr("部队最大生命", "最大HP", "Party Max HP"), j.optInt("partyMaxHp", 1000)),
            Triple("partyAvailCount", tr("每回合出击人数", "出撃枠数", "Deploy Slots"), j.optInt("partyAvailCount", 4)),
            Triple("partyIsFixStatus", tr("锁定属性不被重算 0/1", "ステータス固定 0/1", "Lock Stats 0/1"), j.optInt("partyIsFixStatus", 0)),
            Triple("partyAtk", tr("部队总攻击力", "総攻撃力", "Total ATK"), j.optInt("partyAtk", 500)),
            Triple("atkPerPhys", tr("物理攻击加成%", "物理攻撃%", "Phys ATK %"), j.optInt("atkPerPhys", 0)),
            Triple("atkPerMag", tr("魔法攻击加成%", "魔法攻撃%", "Mag ATK %"), j.optInt("atkPerMag", 0)),
            Triple("defPerPhys", tr("物理防御加成%", "物理防御%", "Phys DEF %"), j.optInt("defPerPhys", 0)),
            Triple("defPerMag", tr("魔法防御加成%", "魔法防御%", "Mag DEF %"), j.optInt("defPerMag", 0)),
            Triple("perCrit", tr("暴击率加成%", "クリティカル%", "Crit %"), j.optInt("perCrit", 0)),
            Triple("perMulti", tr("连击率加成%", "連撃率%", "Multi-Hit %"), j.optInt("perMulti", 0)),
            Triple("perExpUp", tr("经验加成%", "経験値%", "EXP %"), j.optInt("perExpUp", 0)),
            Triple("perFindTreasure", tr("宝箱掉落率%", "宝箱発見率%", "Treasure Drop %"), j.optInt("perFindTreasure", 0))
        )
        showNumberInputDialog(tr("修改部队与属性加成", "部隊・ステータス", "Edit Party & Stats"), fields)
    }

    private fun showEditWorldDialog(j: JSONObject) {
        val fields = listOf(
            Triple("humanCount", tr("人类存活人口", "人類生存人口", "Human Alive"), j.optInt("humanCount", 300000)),
            Triple("humanDead", tr("人类死亡人口", "人類死亡人口", "Human Dead"), j.optInt("humanDead", 0)),
            Triple("seaPlayerArmy", tr("兰斯船团兵力", "ランス船団兵力", "Sea Fleet Army"), j.optInt("seaPlayerArmy", 0)),
            Triple("leazasPArmy", tr("利萨斯我军兵力", "リーザス味方兵力", "Leazas Player Army"), j.optInt("leazasPArmy", 300)),
            Triple("helmanPArmy", tr("赫尔曼我军兵力", "ヘルマン味方兵力", "Helman Player Army"), j.optInt("helmanPArmy", 300)),
            Triple("zethPArmy", tr("赛斯我军兵力", "ゼス味方兵力", "Zeth Player Army"), j.optInt("zethPArmy", 300)),
            Triple("freeCitiesPArmy", tr("自由都市我军兵力", "自由都市味方兵力", "Free Cities Player Army"), j.optInt("freeCitiesPArmy", 300)),
            Triple("leazasEArmy", tr("利萨斯魔军兵力", "リーザス魔軍兵力", "Leazas Enemy Army"), j.optInt("leazasEArmy", 500)),
            Triple("helmanEArmy", tr("赫尔曼魔军兵力", "ヘルマン魔軍兵力", "Helman Enemy Army"), j.optInt("helmanEArmy", 500)),
            Triple("zethEArmy", tr("赛斯魔军兵力", "ゼス魔軍兵力", "Zeth Enemy Army"), j.optInt("zethEArmy", 500)),
            Triple("freeCitiesEArmy", tr("自由都市魔军兵力", "自由都市魔軍兵力", "Free Cities Enemy Army"), j.optInt("freeCitiesEArmy", 500))
        )
        showNumberInputDialog(tr("修改四国兵力与人口", "四国・人口", "Edit World & Armies"), fields)
    }

    private fun showEditCardsDialog() {
        val fields = listOf(
            Triple("setCardCount", tr("全卡牌叠卡设为N张", "全カード枚数指定", "Set All Cards Count"), 99),
            Triple("cardAtkBonus", tr("全卡牌攻击加成", "全カード攻撃加算", "All Cards ATK Bonus"), 999),
            Triple("cardHpBonus", tr("全卡牌生命加成", "全カードHP加算", "All Cards HP Bonus"), 999),
            Triple("setCharStar", tr("全角色星级 1~5", "全キャラ★ 1~5", "All Chars Star 1~5"), 5),
            Triple("setCharExp", tr("全角色经验值", "全キャラ経験値", "All Chars EXP"), 999999)
        )
        showNumberInputDialog(
            tr("修改卡牌与角色", "カード・キャラ", "Edit Cards & Chars"),
            fields,
            confirmHighRisk = true
        )
    }

    private fun dohnaPhaseName(phase: Int): String = when (phase) {
        0 -> tr("回合初", "ターン開始前", "Turn Start")
        1 -> tr("清晨", "朝", "Morning")
        2 -> tr("基地日常", "拠点日常", "Base")
        3 -> tr("行动选择", "行動選択", "Action Select")
        4 -> tr("春销营业", "ハルウリ", "Brothel Work")
        5 -> tr("迷宫抢夺", "ヒトカリ", "Dungeon")
        6 -> tr("特殊顾客", "特別顧客", "Special Guest")
        7 -> tr("回合结算", "ターン終了", "Turn End")
        else -> tr("进行中", "進行中", "Active")
    }

    private fun dohnaWorkerRankName(rank: Int): String =
        arrayOf("D", "C", "C+", "B", "B+", "A", "A+", "S", "S+", "SS").getOrElse(rank) { "D" }

    private fun dohnaWorkerRarityName(rarity: Int): String =
        arrayOf("N", "R", "SR", "SSR", "SSSR", "UR").getOrElse(rarity) { "N" }

    private fun sendDohnaInGameAction(act: JSONObject, toastMsg: String, requireBattle: Boolean = false): Boolean {
        val live = readLiveJson()
        if (!live.optBoolean("inGame", false)) {
            Toast.makeText(
                activity,
                tr("请先进入游戏存档", "ロード後に実行してください", "Load a game first"),
                Toast.LENGTH_SHORT
            ).show()
            return false
        }
        if (requireBattle && !live.optBoolean("inBattle", false)) {
            Toast.makeText(
                activity,
                tr("仅限战斗中使用", "戦闘中のみ使用可能", "Battle only"),
                Toast.LENGTH_SHORT
            ).show()
            return false
        }
        sendAction(act, toastMsg)
        return true
    }

    private fun showBitmaskLocksDialog(
        lockDefs: List<Pair<Int, String>>,
        initialMask: Int,
        applyMask: (Int) -> Unit
    ) {
        var mask = initialMask
        val labels = lockDefs.map { it.second }.toTypedArray()
        val checked = BooleanArray(lockDefs.size) { idx -> (mask and lockDefs[idx].first) != 0 }

        dialogBuilder()
            .setTitle(tr("实时锁定", "リアルタイムロック", "Live Locks"))
            .setMultiChoiceItems(labels, checked) { _, which, isChecked ->
                val bit = lockDefs[which].first
                mask = if (isChecked) (mask or bit) else (mask and bit.inv())
            }
            .setPositiveButton(R.string.ok) { _, _ ->
                applyMask(mask)
                Toast.makeText(activity, tr("已更新锁定项", "ロックを更新しました", "Locks updated"), Toast.LENGTH_SHORT).show()
            }
            .setNeutralButton(tr("全部关闭", "全解除", "Clear All")) { _, _ ->
                applyMask(0)
                Toast.makeText(activity, tr("已关闭全部锁定", "全解除しました", "All locks cleared"), Toast.LENGTH_SHORT).show()
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showDohnaLocksDialog() {
        val lockDefs = listOf(
            GameModifierBridge.LOCK_DD_ALLY_MAX_HP to tr("战斗锁定我方全员满HP", "味方全員HP最大ロック", "Lock Party Max HP"),
            GameModifierBridge.LOCK_DD_ALLY_MAX_MP to tr("战斗锁定我方全员满MP", "味方全員MP最大ロック", "Lock Party Max MP"),
            GameModifierBridge.LOCK_DD_ALLY_MAX_VP to tr("战斗锁定我方全员满怒气VP", "味方全員VP最大ロック", "Lock Party Max VP"),
            GameModifierBridge.LOCK_DD_ONE_HIT_KILL to tr("战斗敌方全员1血秒杀", "敵全員HP1・一撃撃破", "Enemy 1 HP One-Hit Kill"),
            GameModifierBridge.LOCK_DD_INFINITE_MONEY to tr("无限资金 · 保底99999999", "資金無限・99999999維持", "Infinite Money"),
            GameModifierBridge.LOCK_DD_INFINITE_TP to tr("无限调教点 · TP不减", "調教ポイント無限", "Infinite Training Points"),
            GameModifierBridge.LOCK_DD_WORKER_BEST_COND to tr("人材满精神满避孕药且不崩溃不怀孕", "人材メンタル・ピル最大維持", "Keep Workers Best Condition"),
            GameModifierBridge.LOCK_DD_WORK_FREEZE_TIMER to tr("春销营业配对倒计时锁定不减", "ハルウリ制限時間ロック", "Freeze Brothel Match Timer")
        )
        showBitmaskLocksDialog(
            lockDefs,
            GameModifierBridge.getSavedDohnaLockMask(activity)
        ) { GameModifierBridge.setSavedDohnaLockMask(activity, it) }
    }

    private fun showEvenicleLocksDialog() {
        val lockDefs = listOf(
            GameModifierBridge.LOCK_EV_NO_ENCOUNT to tr("禁止随机遇敌 · 安全步数锁定满值", "エンカウント無効・エンカウントゲージ最大維持", "Disable Random Encounters"),
            GameModifierBridge.LOCK_EV_ALLY_FULL_HP to tr("我方全员满 HP 锁定", "味方全員HP最大ロック", "Lock Party Full HP"),
            GameModifierBridge.LOCK_EV_INF_SKILL_P to tr("无限技能点 · SkillP 至少 99", "スキルP無限・最低99維持", "Infinite Skill Points"),
            GameModifierBridge.LOCK_EV_INF_BP to tr("无限 BP · 战斗 BP 满 5 格", "BP無限・5維持", "Infinite BP"),
            GameModifierBridge.LOCK_EV_ONE_HIT_KILL to tr("战斗敌方全员 1 血秒杀", "敵全員HP1・一撃撃破", "Enemy 1 HP One-Hit Kill"),
            GameModifierBridge.LOCK_EV_INFINITE_MONEY to tr("无限所持金 · 保底 9999999", "所持金無限・9999999維持", "Infinite Gold")
        )
        showBitmaskLocksDialog(
            lockDefs,
            GameModifierBridge.getSavedEvenicleLockMask(activity)
        ) { GameModifierBridge.setSavedEvenicleLockMask(activity, it) }
    }

    private fun showEvenicleCommonCheatsDialog() {
        val items = arrayOf(
            tr("所持金增加 10 万", "所持金 +100,000", "Add 100,000 Gold"),
            tr("所持金增加 100 万", "所持金 +1,000,000", "Add 1,000,000 Gold"),
            tr("所持金拉满 99999999", "所持金カンスト 99999999", "Max Gold 99,999,999"),
            tr("出战角色全员满 HP 与满 5 BP", "出撃キャラ全員HP・BP全回復", "Full Heal & BP 5 Party"),
            tr("出战角色技能点全部补满 999", "出撃キャラ スキルP 999", "Set Party Skill Points to 999"),
            tr("出战角色一键暴走强化 9999 HP 与 999 四维", "出撃キャラ最強強化 HP9999・能力999", "Super Boost Active Party"),
            tr("立即触发下次移动遇敌", "次の移動で即エンカウント", "Trigger Instant Encounter"),
            tr("清空当前遇敌危险度至安全状态", "エンカウント危険度を安全に戻す", "Clear Encounter Gauge")
        )
        dialogBuilder()
            .setTitle(tr("常用作弊", "定番チート", "Common Cheats"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(
                        JSONObject().put("evCheatAddMoney", 100000),
                        tr("所持金已增加 10 万", "所持金 +100,000 を適用", "Added 100,000 Gold")
                    )
                    1 -> sendDohnaInGameAction(
                        JSONObject().put("evCheatAddMoney", 1000000),
                        tr("所持金已增加 100 万", "所持金 +1,000,000 を適用", "Added 1,000,000 Gold")
                    )
                    2 -> confirmHighRiskAction(items[2]) {
                        sendDohnaInGameAction(
                            JSONObject().put("evCheatMaxMoney", true),
                            tr("所持金已拉满 99999999", "所持金を最大にしました", "Max Gold applied")
                        )
                    }
                    3 -> sendDohnaInGameAction(
                        JSONObject().put("evCheatPartyFullHeal", true),
                        tr("出战角色已回满 HP 与 BP", "HP・BPを全回復しました", "Party healed & BP filled")
                    )
                    4 -> confirmHighRiskAction(items[4]) {
                        sendDohnaInGameAction(
                            JSONObject().put("evCheatPartySkillP999", true),
                            tr("出战角色技能点已设为 999", "スキルPを999にしました", "Party SkillP set to 999")
                        )
                    }
                    5 -> confirmHighRiskAction(items[5]) {
                        sendDohnaInGameAction(
                            JSONObject().put("evCheatPartyBoost", true),
                            tr("出战角色一键强化完成", "出撃キャラを強化しました", "Party boosted")
                        )
                    }
                    6 -> sendDohnaInGameAction(
                        JSONObject().put("evCheatTriggerEncounter", true),
                        tr("下次大地图移动将立即遇敌", "次の移動でエンカウントします", "Instant encounter armed")
                    )
                    7 -> sendDohnaInGameAction(
                        JSONObject().put("evCheatClearEncounter", true),
                        tr("遇敌危险度已重置为安全状态", "エンカウントをリセットしました", "Encounter gauge cleared")
                    )
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showEvenicleBattleQuickDialog() {
        val items = arrayOf(
            tr("敌方全员 HP 设为 1", "敵全員のHPを1にする", "Set All Enemies HP to 1"),
            tr("我方全员满 HP 与满 5 BP", "味方全員HP・BP全回復", "Full Heal & BP 5 Allies")
        )
        dialogBuilder()
            .setTitle(tr("战斗指令", "戦闘クイック", "Battle Actions"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(
                        JSONObject().put("evBattle1HpEnemies", true),
                        tr("敌方全员 HP 已设为 1", "敵全員のHPを1にしました", "Enemies HP set to 1"),
                        requireBattle = true
                    )
                    1 -> sendDohnaInGameAction(
                        JSONObject().put("evBattleHealAllies", true),
                        tr("我方全员已回满 HP 与 BP", "味方全員を全回復しました", "Allies healed"),
                        requireBattle = true
                    )
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showEvenicleEditMoneyDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val encNow = j.optInt("encountNow", 0)
        val encMax = j.optInt("encountMax", 0)
        showDohnaFormDialog(
            title = tr("修改所持金", "所持金変更", "Edit Gold"),
            summary = tr("当前遇敌安全步数：$encNow / $encMax", "現在のエンカウント残値：$encNow / $encMax", "Encounter bar: $encNow / $encMax"),
            fields = listOf(Triple("evMoney", tr("所持金 GOLD", "所持金 GOLD", "Gold"), j.optInt("money", 0))),
            prefillValues = true
        ) { vals ->
            vals["evMoney"]?.let { m ->
                sendDohnaInGameAction(JSONObject().put("evMoney", m), tr("所持金已修改", "所持金を変更しました", "Gold updated"))
            }
        }
    }

    private fun showSrLocksDialog() {
        val lockDefs = listOf(
            GameModifierBridge.LOCK_SR_INF_GOLD to tr("无限金钱 · 保底 999999", "金無限・999999維持", "Infinite Gold"),
            GameModifierBridge.LOCK_SR_INF_AP to tr("无限行动次数 · 回合行动点满值", "行動回数無限", "Infinite Actions (AP)"),
            GameModifierBridge.LOCK_SR_MAX_SAT to tr("最大满足度 · 保底 999", "満足度999維持", "Max Satisfaction"),
            GameModifierBridge.LOCK_SR_ALLY_FULL_HP to tr("我方合战满兵力与满技数", "味方兵数・技回数維持", "Party Full Troops & Skills"),
            GameModifierBridge.LOCK_SR_ONE_HIT_KILL to tr("敌方 1 兵秒杀 · 合战敌兵设为 1", "敵兵数1・一撃撃破", "Enemy 1 Troop"),
            GameModifierBridge.LOCK_SR_UNLIM_ACTION to tr("我方全员无限行动 · 清除已行动", "味方全員無限行動", "Unlimited Char Actions")
        )
        showBitmaskLocksDialog(
            lockDefs,
            GameModifierBridge.getSavedSrLockMask(activity)
        ) { GameModifierBridge.setSavedSrLockMask(activity, it) }
    }

    private fun showSrCommonCheatsDialog() {
        val items = arrayOf(
            tr("金钱增加 10 万", "金 +100,000", "Add 100,000 Gold"),
            tr("金钱增加 100 万", "金 +1,000,000", "Add 1,000,000 Gold"),
            tr("金钱设为 999999", "金 999999 設定", "Set Gold 999,999"),
            tr("当前回合行动次数补满", "行動回数全回復", "Refill Turn Actions (AP)"),
            tr("行动上限设为 9 并回满", "最大行動回数 9", "Set Max AP = 9 & Refill"),
            tr("满足度拉满 999", "満足度 999", "Max Satisfaction 999"),
            tr("个人兵数上限设为 9999", "個人兵数限界 9999", "Set Troop Limit 9999"),
            tr("重置全阵营角色本回合行动状态", "味方行動済み解除", "Reset All Actions"),
            tr("我方全员兵力与技数补满", "味方全員兵数・技回復", "Heal All Party Troops & Skills"),
            tr("一键全军超强化 (9999兵/99四维/99好感)", "全武将超強化 (兵9999/全能力99)", "Super Boost All Party Generals"),
            tr("解锁二周目与全部通关奖励 (支持大战国)", "2周目・全クリア特典解放 (大戦国対応)", "Unlock NG+ & All Clear Bonuses (incl. DSR)"),
            tr("解锁全 CG / 回想与 BGM", "全CG・回想・BGM解放", "Unlock All CG, Replay & BGM")
        )
        dialogBuilder()
            .setTitle(tr("常用作弊与二周目解锁", "定番チート・2周目解放", "Common Cheats & NG+"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(JSONObject().put("srAddGold", 100000), tr("金钱已增加 10 万", "金 +100,000 を適用", "Added 100,000 Gold"))
                    1 -> sendDohnaInGameAction(JSONObject().put("srAddGold", 1000000), tr("金钱已增加 100 万", "金 +1,000,000 を適用", "Added 1,000,000 Gold"))
                    2 -> confirmHighRiskAction(items[2]) {
                        sendDohnaInGameAction(JSONObject().put("srGold", 999999), tr("金钱已设为 999999", "金を999999に設定", "Gold set to 999,999"))
                    }
                    3 -> sendDohnaInGameAction(JSONObject().put("srRefillAp", true), tr("行动次数已补满", "行動回数を回復しました", "Actions refilled"))
                    4 -> confirmHighRiskAction(items[4]) {
                        sendDohnaInGameAction(JSONObject().put("srApMax", 9).put("srAp", 9), tr("行动上限已设为 9", "最大行動回数を9に設定", "Max AP set to 9"))
                    }
                    5 -> confirmHighRiskAction(items[5]) {
                        sendDohnaInGameAction(JSONObject().put("srSatisfaction", 999), tr("满足度已设为 999", "満足度を999にしました", "Satisfaction set to 999"))
                    }
                    6 -> confirmHighRiskAction(items[6]) {
                        sendDohnaInGameAction(JSONObject().put("srTroopLimit", 9999), tr("兵数上限已设为 9999", "兵数限界を9999に設定", "Troop limit set to 9999"))
                    }
                    7 -> sendDohnaInGameAction(JSONObject().put("srResetAllActions", true), tr("已重置全员行动状态", "行動済みを解除しました", "All actions reset"))
                    8 -> sendDohnaInGameAction(JSONObject().put("srHealAllTroops", true), tr("已回满全体兵力与技数", "全員の兵数・技を回復しました", "Party troops healed"))
                    9 -> confirmHighRiskAction(items[9]) {
                        sendDohnaInGameAction(JSONObject().put("srBoostAllParty", true), tr("全军超强化已完成", "全武将を強化しました", "All party generals boosted"))
                    }
                    10 -> confirmHighRiskAction(
                        items[10],
                        detail = tr(
                            "将在全局系统存档中解锁正史/各路线通关标志、全国版、999 通关点数、全部势力武将与道具奖励及大战国周回标志（开新档即可体验二周目）。",
                            "共通セーブに各ルートクリア・全国版・999P・全ボーナスおよび大戦国周回フラグを書き込みます（ニューゲームから有効）。",
                            "Unlocks route clears, National Mode, 999+ bonus points, all faction/item bonuses, and Dai Sengoku NG+ flags in the global system save (takes effect on New Game)."
                        ),
                        isGlobalSave = true
                    ) {
                        sendAction(
                            JSONObject().put("srUnlockNgPlus", true),
                            tr("已解锁二周目与通关奖励并保存，开始新游戏即可生效", "2周目・全クリア特典を解放して保存しました", "Unlocked NG+ & clear bonuses (saved)")
                        )
                    }
                    11 -> confirmHighRiskAction(items[11], isGlobalSave = true) {
                        sendAction(
                            JSONObject().put("srUnlockGallery", true),
                            tr("已解锁全部 CG / 回想与 BGM 并保存", "全CG・回想・BGMを解放して保存しました", "Unlocked all CG, replay & BGM (saved)")
                        )
                    }
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showSrBattleQuickDialog() {
        val items = arrayOf(
            tr("合战敌方全员兵力设为 1", "敵全員の兵数を1にする", "Set All Enemies Troops to 1"),
            tr("合战我方全员满兵力与技数", "味方全員の兵数・技を回復", "Heal All Ally Troops & Skills"),
            tr("重置我方全员行动状态", "味方全員を行動可能にする", "Reset All Character Actions")
        )
        dialogBuilder()
            .setTitle(tr("战斗指令", "戦闘クイック", "Battle Actions"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(
                        JSONObject().put("srBattle1HpEnemies", true),
                        tr("敌方全员兵力已设为 1", "敵兵数を1にしました", "Enemies set to 1 troop"),
                        requireBattle = true
                    )
                    1 -> sendDohnaInGameAction(
                        JSONObject().put("srHealAllTroops", true),
                        tr("我方已回满兵力与技数", "味方兵数・技を回復しました", "Allies healed"),
                        requireBattle = true
                    )
                    2 -> sendDohnaInGameAction(
                        JSONObject().put("srResetAllActions", true),
                        tr("已重置全员行动状态", "行動状態をリセットしました", "Actions reset")
                    )
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showSrEditResourcesDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val fields = listOf(
            Triple("srGold", tr("金钱 GOLD", "金 GOLD", "Gold"), j.optInt("gold", 0)),
            Triple("srAp", tr("当前行动次数 AP", "現在行動回数", "Current AP"), j.optInt("ap", 0)),
            Triple("srApMax", tr("最大行动次数", "最大行動回数", "Max AP"), j.optInt("apMax", 0)),
            Triple("srSatisfaction", tr("满足度", "満足度", "Satisfaction"), j.optInt("satisfaction", 0)),
            Triple("srTroopLimit", tr("个人兵数上限", "個人兵数限界", "Troop Limit"), j.optInt("troopLimit", 0))
        )
        showDohnaFormDialog(
            title = tr("资源与合战数值", "資源・行動設定", "Resources & AP"),
            summary = tr("当前第 ${j.optInt("turn", 0)} 回合", "現在 ${j.optInt("turn", 0)} ターン", "Turn ${j.optInt("turn", 0)}"),
            fields = fields,
            prefillValues = true
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val act = JSONObject()
            for ((k, v) in vals) act.put(k, v)
            sendDohnaInGameAction(act, tr("资源数值已生效", "リソースを更新しました", "Resources updated"))
        }
    }

    private fun showSrSelectCharDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val arr = j.optJSONArray("srCharacters")
        if (arr == null || arr.length() == 0) {
            Toast.makeText(activity, tr("暂无武将数据", "武将データなし", "No generals"), Toast.LENGTH_SHORT).show()
            return
        }
        val options = mutableListOf<Triple<Int, JSONObject?, String>>()
        val defFaction = arr.optJSONObject(0)?.optInt("factionIdx", 1) ?: 1
        options.add(Triple(-1, null, tr("批量：全阵营在籍武将", "一括：自勢力全武将", "Batch: All Party Generals")))
        for (i in 0 until arr.length()) {
            val c = arr.optJSONObject(i) ?: continue
            val cid = c.optInt("charIdx", -1)
            val name = c.optString("name", "#$cid")
            val trp = c.optInt("troops", 0)
            val tmax = c.optInt("troopsMax", 0)
            val atk = c.optInt("atk", 0)
            val def = c.optInt("def", 0)
            val intel = c.optInt("intel", 0)
            val spd = c.optInt("spd", 0)
            options.add(Triple(cid, c, "$name · 兵 $trp/$tmax · 攻$atk 防$def 智$intel 速$spd"))
        }
        dialogBuilder()
            .setTitle(tr("武将属性", "武将編集", "Generals"))
            .setItems(options.map { it.third }.toTypedArray()) { _, which ->
                val chosen = options.getOrNull(which) ?: return@setItems
                val fIdx = chosen.second?.optInt("factionIdx", defFaction) ?: defFaction
                showSrEditCharDialog(fIdx, chosen.first, chosen.second, chosen.third)
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showSrEditCharDialog(factionIdx: Int, charIdx: Int, c: JSONObject?, title: String) {
        val single = c != null
        val fields = listOf(
            Triple("troops", tr("当前兵力", "現在兵数", "Troops"), c?.optInt("troops", 100) ?: 9999),
            Triple("troopsMax", tr("最大兵力", "最大兵数", "Max Troops"), c?.optInt("troopsMax", 100) ?: 9999),
            Triple("atk", tr("攻击", "攻撃", "ATK"), c?.optInt("atk", 5) ?: 99),
            Triple("def", tr("防御", "防御", "DEF"), c?.optInt("def", 5) ?: 99),
            Triple("intel", tr("智力", "知力", "INT"), c?.optInt("intel", 5) ?: 99),
            Triple("spd", tr("速度", "速度", "SPD"), c?.optInt("spd", 5) ?: 99),
            Triple("love", tr("好感度", "好感度", "Affection"), c?.optInt("love", 0) ?: 99),
            Triple("wazaNow", tr("当前技数", "現在技回数", "Skill Uses"), c?.optInt("wazaNow", 0) ?: 9),
            Triple("wazaMax", tr("最大技数", "最大技回数", "Max Skill Uses"), c?.optInt("wazaMax", 3) ?: 9),
            Triple("resetAction", tr("重置已行动 (1=清零)", "行動済リセット (1=解除)", "Reset Action (1=Yes)"), 0)
        )
        val neutralLabel = tr("一键强化", "最大強化", "Max Boost")
        showDohnaFormDialog(
            title = title,
            summary = if (single) {
                val done = if (c!!.optInt("actionDone", 0) != 0) tr("已行动", "行動済", "Acted") else tr("可行动", "未行動", "Ready")
                tr("当前状态：$done", "現在状態：$done", "Status: $done")
            } else {
                tr("留空的项保持原值不变", "空欄の項目は変更しません", "Leave blank to keep value")
            },
            fields = fields,
            prefillValues = single,
            blankByDefaultKeys = setOf("resetAction"),
            neutralActionLabel = neutralLabel,
            onNeutralAction = {
                confirmHighRiskAction("$title · $neutralLabel") {
                    val boost = JSONObject().apply {
                        put("factionIdx", factionIdx)
                        put("charIdx", charIdx)
                        put("troops", 9999)
                        put("troopsMax", 9999)
                        put("atk", 99)
                        put("def", 99)
                        put("intel", 99)
                        put("spd", 99)
                        put("love", 99)
                        put("resetAction", true)
                    }
                    sendDohnaInGameAction(
                        JSONObject().put("srCharEdit", boost),
                        tr("武将强化已生效", "武将を強化しました", "General boosted")
                    )
                }
            }
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val ce = JSONObject().put("factionIdx", factionIdx).put("charIdx", charIdx)
            for ((k, v) in vals) {
                if (k == "resetAction") {
                    if (v != 0) ce.put(k, true)
                } else {
                    ce.put(k, v)
                }
            }
            if (ce.length() <= 2) return@showDohnaFormDialog
            val apply: () -> Unit = {
                sendDohnaInGameAction(
                    JSONObject().put("srCharEdit", ce),
                    tr("武将属性已更新", "武将ステータスを更新しました", "General updated")
                )
            }
            if (charIdx < 0) {
                confirmHighRiskAction(title, onConfirm = apply)
            } else {
                apply()
            }
        }
    }

    private fun srItemTypeLabel(type: Int): String = when (type) {
        1 -> tr("消耗品", "消費", "Consumable")
        2 -> tr("可装备", "装備", "Equip")
        3 -> tr("固定装备", "固定装備", "Fixed")
        9 -> tr("事件物品", "イベント", "Event")
        else -> tr("其他", "その他", "Other")
    }

    private fun showSrItemsDialog(initial: JSONObject = readLiveJson()) {
        if (!initial.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }

        val useModItems = initial.optJSONArray("modItems") != null && initial.optJSONArray("srItems") == null
        val isCardMode = initial.optString("modItemKind", "") == "card"

        data class SrItemRow(
            val id: Int,
            val modId: String,
            val category: String,
            val name: String,
            val desc: String,
            val type: Int,
            var count: Int,
            val maxCount: Int,
            var found: Boolean,
            val stackable: Boolean,
            var owner: String
        )

        fun parseItems(src: JSONObject): MutableList<SrItemRow> {
            val out = mutableListOf<SrItemRow>()
            val modArr = src.optJSONArray("modItems")
            val srArr = src.optJSONArray("srItems")
            val arr = (if (useModItems || srArr == null) modArr else srArr) ?: return out
            val readingMod = arr === modArr
            for (i in 0 until arr.length()) {
                val o = arr.optJSONObject(i) ?: continue
                val modId = if (readingMod) o.optString("id", "").trim() else ""
                val id = o.optInt("itemId", if (readingMod) i + 1 else -1)
                val name = o.optString("name", "").trim()
                if (name.isEmpty() || (readingMod && modId.isEmpty()) || (!readingMod && id < 1)) continue
                val stackable = o.optBoolean("stackable", readingMod)
                val maxCnt = o.optInt("maxCount", if (stackable) 99 else 1).coerceAtLeast(1)
                out.add(
                    SrItemRow(
                        id = id,
                        modId = modId,
                        category = o.optString("category", ""),
                        name = name,
                        desc = o.optString("desc", "").trim(),
                        type = o.optInt("type", 0),
                        count = o.optInt("count", 0),
                        maxCount = maxCnt,
                        found = o.optBoolean("found", o.optInt("count", 0) > 0),
                        stackable = stackable,
                        owner = o.optString("owner", "").trim()
                    )
                )
            }
            return out
        }

        var items = parseItems(initial)
        if (items.isEmpty()) {
            Toast.makeText(activity, tr("暂无物品数据", "アイテムデータなし", "No items available"), Toast.LENGTH_SHORT).show()
            return
        }

        val uiCtx = AppSettings.wrapDialogContext(activity)
        val accent = currentGameAccentColor()
        val onAccent = UiKit.contrastOn(accent)
        val textPrimary = UiKit.themeColor(uiCtx, android.R.attr.textColorPrimary, android.R.color.primary_text_dark)
        var query = ""
        var selectedCat = 0 // 0=all, 1=consumable, 2=equip, 3=fixed, 9=event, -1=owned

        val maxListH = (activity.resources.displayMetrics.heightPixels * 0.65f).toInt().coerceAtLeast(dp(120))
        var boundedListH = maxListH
        val listContainer = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
        }
        val listScroll = object : ScrollView(uiCtx) {
            override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
                val mode = MeasureSpec.getMode(heightMeasureSpec)
                val size = MeasureSpec.getSize(heightMeasureSpec)
                val limit = boundedListH.coerceAtLeast(0)
                val targetSpec = when (mode) {
                    MeasureSpec.UNSPECIFIED -> MeasureSpec.makeMeasureSpec(limit, MeasureSpec.AT_MOST)
                    else -> MeasureSpec.makeMeasureSpec(minOf(size, limit), MeasureSpec.AT_MOST)
                }
                super.onMeasure(widthMeasureSpec, targetSpec)
            }
        }.apply {
            isVerticalScrollBarEnabled = true
            isScrollbarFadingEnabled = false
            clipToPadding = false
            setPadding(0, 0, 0, dp(8))
            addView(
                listContainer,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                )
            )
        }

        val root = object : LinearLayout(uiCtx) {
            override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
                val hMode = MeasureSpec.getMode(heightMeasureSpec)
                val hSize = MeasureSpec.getSize(heightMeasureSpec)
                var headerH = paddingTop + paddingBottom
                for (i in 0 until childCount) {
                    val child = getChildAt(i)
                    if (child === listScroll || child.visibility == View.GONE) continue
                    measureChildWithMargins(child, widthMeasureSpec, 0, heightMeasureSpec, 0)
                    val lp = child.layoutParams as MarginLayoutParams
                    headerH += child.measuredHeight + lp.topMargin + lp.bottomMargin
                }
                val lpScroll = listScroll.layoutParams as MarginLayoutParams
                boundedListH = if (hMode != MeasureSpec.UNSPECIFIED && hSize > 0) {
                    val avail = (hSize - headerH - lpScroll.topMargin - lpScroll.bottomMargin).coerceAtLeast(0)
                    minOf(avail, maxListH)
                } else {
                    val screenH = activity.resources.displayMetrics.heightPixels
                    val fallbackAvail = (screenH - headerH - dp(160) - lpScroll.topMargin - lpScroll.bottomMargin)
                        .coerceAtLeast(dp(100))
                    minOf(fallbackAvail, maxListH)
                }
                super.onMeasure(widthMeasureSpec, heightMeasureSpec)
            }
        }.apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(14), dp(10), dp(14), dp(6))
        }

        val searchBox = EditText(uiCtx).apply {
            hint = tr("搜索物品名称 / 说明 / 编号…", "アイテム名・説明・IDで検索…", "Search name, description, or ID…")
            isSingleLine = true
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
            setPadding(dp(10), dp(8), dp(10), dp(8))
        }
        root.addView(searchBox, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = dp(8) })

        val categories = listOf(
            0 to tr("全部", "すべて", "All"),
            1 to tr("消耗品", "消費", "Consumable"),
            2 to tr("可装备", "装備", "Equip"),
            3 to tr("固定装备", "固定装備", "Fixed"),
            9 to tr("事件物品", "イベント", "Event"),
            -1 to tr("已持有", "所持中", "Owned")
        )
        val catRow = LinearLayout(uiCtx).apply { orientation = LinearLayout.HORIZONTAL }
        val catButtons = mutableMapOf<Int, TextView>()

        val catScroll = HorizontalScrollView(uiCtx).apply {
            isHorizontalScrollBarEnabled = false
            addView(catRow)
        }
        root.addView(catScroll, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = dp(8) })

        val summaryTv = TextView(uiCtx).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            alpha = 0.78f
        }
        root.addView(summaryTv, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = dp(6) })

        val batchRow = LinearLayout(uiCtx).apply { orientation = LinearLayout.HORIZONTAL }

        var dialogRef: AlertDialog? = null
        var pendingSyncRunnable: Runnable? = null
        var rebuildRows: (Boolean) -> Unit = {}

        fun scheduleVmSync() {
            pendingSyncRunnable?.let { mainHandler.removeCallbacks(it) }
            val r = Runnable {
                pendingSyncRunnable = null
                val dlg = dialogRef
                if (activity.isFinishing || activity.isDestroyed || dlg == null || !dlg.isShowing) return@Runnable
                val fresh = readLiveJson()
                if (fresh.optBoolean("inGame", false)) {
                    val parsed = parseItems(fresh)
                    if (parsed.isNotEmpty()) {
                        items = parsed
                        rebuildRows(true)
                    }
                }
            }
            pendingSyncRunnable = r
            mainHandler.postDelayed(r, 260L)
        }

        fun applyItemCount(item: SrItemRow, nextCount: Int) {
            val clamped = nextCount.coerceIn(0, item.maxCount)
            val payload = if (item.modId.isNotEmpty()) {
                JSONObject().put("modItemEdit", JSONObject().put("id", item.modId).put("count", clamped))
            } else {
                JSONObject().put("srItemEdit", JSONObject().put("itemId", item.id).put("count", clamped))
            }
            val toastText = if (clamped == 0) {
                tr("已移除：${item.name}", "削除しました：${item.name}", "Removed: ${item.name}")
            } else if (item.stackable) {
                tr("${item.name} → ×$clamped", "${item.name} → ×$clamped", "${item.name} → ×$clamped")
            } else {
                tr("已获得：${item.name}", "入手しました：${item.name}", "Obtained: ${item.name}")
            }
            if (!sendDohnaInGameAction(payload, toastText)) return
            val target = items.firstOrNull { if (item.modId.isNotEmpty()) it.modId == item.modId else it.id == item.id } ?: item
            target.count = clamped
            if (clamped > 0) target.found = true
            if (clamped == 0) target.owner = ""
            rebuildRows(true)
            scheduleVmSync()
        }

        fun promptExactCount(item: SrItemRow) {
            val input = EditText(uiCtx).apply {
                inputType = InputType.TYPE_CLASS_NUMBER
                setText(item.count.toString())
                setSelection(text.length)
            }
            val wrap = LinearLayout(uiCtx).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(dp(20), dp(10), dp(20), dp(4))
                addView(input)
            }
            dialogBuilder()
                .setTitle("${item.name} (0-${item.maxCount})")
                .setView(wrap)
                .setPositiveButton(R.string.ok) { _, _ ->
                    val parsed = input.text?.toString()?.trim()?.toIntOrNull()
                    if (parsed != null) {
                        applyItemCount(item, parsed)
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        }

        fun makeActionChip(label: String, highlighted: Boolean = false, enabled: Boolean = true, onClick: () -> Unit): TextView {
            return TextView(uiCtx).apply {
                text = label
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
                setTypeface(typeface, Typeface.BOLD)
                gravity = Gravity.CENTER
                setPadding(dp(10), dp(5), dp(10), dp(5))
                isEnabled = enabled
                alpha = if (enabled) 1f else 0.38f
                background = GradientDrawable().apply {
                    cornerRadius = dp(8).toFloat()
                    setColor(if (highlighted) accent else 0x26888888)
                }
                setTextColor(if (highlighted) onAccent else textPrimary)
                if (enabled) setOnClickListener { onClick() }
            }
        }

        fun updateCatChipStyles() {
            for ((catId, tv) in catButtons) {
                val active = catId == selectedCat
                tv.background = GradientDrawable().apply {
                    cornerRadius = dp(14).toFloat()
                    setColor(if (active) accent else 0x22888888)
                }
                tv.setTextColor(if (active) onAccent else textPrimary)
            }
        }

        for ((catId, catLabel) in categories) {
            val chip = TextView(uiCtx).apply {
                text = catLabel
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
                setTypeface(typeface, Typeface.BOLD)
                setPadding(dp(11), dp(5), dp(11), dp(5))
                setOnClickListener {
                    selectedCat = catId
                    updateCatChipStyles()
                    rebuildRows(false)
                }
            }
            catButtons[catId] = chip
            catRow.addView(chip, LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { rightMargin = dp(6) })
        }
        updateCatChipStyles()

        val allConsBtn = makeActionChip(tr("全部消耗品 ×99", "全消費 ×99", "All Consumables ×99")) {
            confirmHighRiskAction(tr("获得全部消耗品 ×99", "全消費アイテム ×99", "Give All Consumables ×99")) {
                sendDohnaInGameAction(
                    JSONObject().put("srGiveAllConsumables", true),
                    tr("全部消耗品已补满 ×99", "全消費アイテムを99個にしました", "All consumables set to ×99")
                )
                for (it in items) {
                    if (it.type == 1) {
                        it.count = maxOf(it.count, 99)
                        it.found = true
                    }
                }
                rebuildRows(true)
                scheduleVmSync()
            }
        }
        val allEqBtn = makeActionChip(tr("全部普通装备", "全通常装備", "All Equippable")) {
            confirmHighRiskAction(tr("获得全部普通装备", "全通常装備を入手", "Give All Equippable Items")) {
                sendDohnaInGameAction(
                    JSONObject().put("srGiveAllEquips", true),
                    tr("已获得全部普通装备", "全通常装備を入手しました", "Obtained all equippable items")
                )
                for (it in items) {
                    if (it.type == 2) {
                        it.count = maxOf(it.count, 1)
                        it.found = true
                    }
                }
                rebuildRows(true)
                scheduleVmSync()
            }
        }
        if (!useModItems) {
            batchRow.addView(allConsBtn, LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f
            ).apply { rightMargin = dp(6) })
            batchRow.addView(allEqBtn, LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f
            ))
            root.addView(batchRow, LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = dp(8) })
        }

        root.addView(listScroll, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
        ))

        rebuildRows = { preserveScroll ->
            val savedScrollY = if (preserveScroll) listScroll.scrollY else 0
            listContainer.removeAllViews()
            val q = query.trim().lowercase()
            val ownedCount = items.count { it.count > 0 }
            val filtered = items.filter { it ->
                val catOk = if (it.modId.isNotEmpty()) {
                    when (selectedCat) {
                        0 -> true
                        -1 -> it.count > 0
                        1 -> it.category == "consumable"
                        2 -> it.category == "equip"
                        3 -> it.category == "badge" || it.category == "card"
                        9 -> it.category == "key" || it.category == "item"
                        else -> false
                    }
                } else {
                    when (selectedCat) {
                        0 -> true
                        -1 -> it.count > 0
                        else -> it.type == selectedCat
                    }
                }
                val qOk = q.isEmpty() ||
                    it.name.lowercase().contains(q) ||
                    it.desc.lowercase().contains(q) ||
                    it.id.toString() == q ||
                    "#${it.id}" == q
                catOk && qOk
            }
            summaryTv.text = tr(
                "已持有 $ownedCount / ${items.size} · 当前显示 ${filtered.size} 项",
                "所持 $ownedCount / ${items.size} · 表示 ${filtered.size} 件",
                "Owned $ownedCount / ${items.size} · Showing ${filtered.size}"
            )

            if (filtered.isEmpty()) {
                listContainer.addView(TextView(uiCtx).apply {
                    text = tr("没有匹配的物品", "一致するアイテムがありません", "No matching items")
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                    alpha = 0.65f
                    gravity = Gravity.CENTER
                    setPadding(dp(8), dp(24), dp(8), dp(24))
                })
            } else {
                for (item in filtered) {
                    val card = LinearLayout(uiCtx).apply {
                        orientation = LinearLayout.VERTICAL
                        setPadding(dp(10), dp(8), dp(10), dp(8))
                        background = GradientDrawable().apply {
                            cornerRadius = dp(10).toFloat()
                            setColor(if (item.count > 0) 0x1E4CAF50 else 0x14888888)
                        }
                    }

                    val topRow = LinearLayout(uiCtx).apply {
                        orientation = LinearLayout.HORIZONTAL
                        gravity = Gravity.CENTER_VERTICAL
                    }
                    val titleTv = TextView(uiCtx).apply {
                        text = "#${item.id}  ${item.name}"
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
                        setTypeface(typeface, Typeface.BOLD)
                    }
                    val statusText = when {
                        item.count <= 0 -> tr("未持有", "未所持", "None")
                        item.stackable -> "×${item.count}"
                        else -> tr("已持有", "所持中", "Owned")
                    }
                    val statusTv = TextView(uiCtx).apply {
                        text = statusText
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
                        setTypeface(typeface, Typeface.BOLD)
                        setTextColor(if (item.count > 0) accent else 0xFF888888.toInt())
                    }
                    topRow.addView(titleTv, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                    topRow.addView(statusTv)
                    card.addView(topRow)

                    val metaParts = mutableListOf(srItemTypeLabel(item.type))
                    if (item.owner.isNotEmpty()) {
                        metaParts.add(tr("装备中：${item.owner}", "装備中：${item.owner}", "Equipped: ${item.owner}"))
                    }
                    if (item.desc.isNotEmpty()) {
                        metaParts.add(item.desc)
                    }
                    val metaTv = TextView(uiCtx).apply {
                        text = metaParts.joinToString(" · ")
                        setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
                        alpha = 0.76f
                        maxLines = 2
                    }
                    card.addView(metaTv, LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
                    ).apply { topMargin = dp(2) })

                    val btnRow = LinearLayout(uiCtx).apply {
                        orientation = LinearLayout.HORIZONTAL
                        gravity = Gravity.END
                    }
                    val btnLp = {
                        LinearLayout.LayoutParams(
                            ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT
                        ).apply { leftMargin = dp(6) }
                    }
                    if (item.stackable) {
                        btnRow.addView(makeActionChip("+1", highlighted = true, enabled = item.count < item.maxCount) {
                            applyItemCount(item, item.count + 1)
                        }, btnLp())
                        btnRow.addView(makeActionChip("+10", enabled = item.count < item.maxCount) {
                            applyItemCount(item, item.count + 10)
                        }, btnLp())
                        btnRow.addView(makeActionChip("${item.maxCount}", enabled = item.count < item.maxCount) {
                            applyItemCount(item, item.maxCount)
                        }, btnLp())
                        btnRow.addView(makeActionChip(tr("数量", "個数", "Set")) {
                            promptExactCount(item)
                        }, btnLp())
                        btnRow.addView(makeActionChip(tr("清0", "0にする", "Clear"), enabled = item.count > 0) {
                            applyItemCount(item, 0)
                        }, btnLp())
                    } else if (item.count > 0) {
                        btnRow.addView(makeActionChip(tr("移除", "削除", "Remove")) {
                            applyItemCount(item, 0)
                        }, btnLp())
                    } else {
                        btnRow.addView(makeActionChip(tr("获得", "入手", "Give"), highlighted = true) {
                            applyItemCount(item, 1)
                        }, btnLp())
                    }
                    card.addView(btnRow, LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
                    ).apply { topMargin = dp(6) })

                    listContainer.addView(card, LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
                    ).apply { bottomMargin = dp(6) })
                }
            }
            listScroll.post { listScroll.scrollTo(0, savedScrollY) }
        }

        searchBox.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {
                query = s?.toString() ?: ""
                rebuildRows(false)
            }
            override fun afterTextChanged(s: Editable?) {}
        })

        rebuildRows(false)
        val dlg = dialogBuilder()
            .setTitle(
                if (isCardMode) tr("自选卡牌（已拥有）", "カード選択（所持済）", "Card Picker (Owned)")
                else if (useModItems) tr("自选物品", "アイテム選択", "Item Picker")
                else tr("战国兰斯 · 自选物品", "戦国ランス · アイテム選択", "Sengoku Rance · Item Picker")
            )
            .setView(root)
            .setNeutralButton(tr("刷新", "更新", "Refresh"), null)
            .setNegativeButton(tr("关闭", "閉じる", "Close"), null)
            .show()
        dlg.window?.setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE)
        dialogRef = dlg
        dlg.getButton(AlertDialog.BUTTON_NEUTRAL)?.setOnClickListener {
            val fresh = readLiveJson()
            if (fresh.optBoolean("inGame", false)) {
                val parsed = parseItems(fresh)
                if (parsed.isNotEmpty()) {
                    items = parsed
                    rebuildRows(true)
                    Toast.makeText(activity, tr("已刷新物品列表", "アイテム一覧を更新しました", "Item list refreshed"), Toast.LENGTH_SHORT).show()
                }
            }
        }
    }

    private fun showR01LocksDialog() {
        val lockDefs = listOf(
            GameModifierBridge.LOCK_R01_FULL_HP to tr("满血锁血 · 保持最大 HP", "HP最大維持", "Keep Full HP"),
            GameModifierBridge.LOCK_R01_ONE_HIT_KILL to tr("战斗秒杀 · 敌人 1 血", "敵HP1・一撃撃破", "One-Hit Kill"),
            GameModifierBridge.LOCK_R01_INF_GOLD to tr("无限金钱 · 保底 888888", "所持金888888維持", "Infinite Gold"),
            GameModifierBridge.LOCK_R01_DROP_100 to tr("100% 宝箱与卡片掉落", "ドロップ率100%", "100% Drop Rate"),
            GameModifierBridge.LOCK_R01_NO_DEBUFF to tr("免疫异常状态", "状態異常無効", "Immunity to Debuffs")
        )
        showBitmaskLocksDialog(
            lockDefs,
            GameModifierBridge.getSavedR01LockMask(activity)
        ) { GameModifierBridge.setSavedR01LockMask(activity, it) }
    }

    private fun showR01CommonCheatsDialog() {
        val items = arrayOf(
            tr("所持金增加 1 万", "所持金 +10,000", "Add 10,000 Gold"),
            tr("所持金增加 10 万", "所持金 +100,000", "Add 100,000 Gold"),
            tr("所持金设为 999999", "所持金 999999", "Set Gold 999,999"),
            tr("恢复满 HP", "HP全回復", "Full Heal HP"),
            tr("手持与仓库芯片容量拉满 (99 / 999)", "チップ所持枠最大化 (99 / 999)", "Max Chip Capacity (99 / 999)"),
            tr("兰斯超强化 · Lv50 上限999 HP999 幸运99", "ランス超強化 · Lv50 HP999 運99", "Super Boost Rance"),
            tr("解锁全 CG / 音乐 / 回想鉴赏", "CG・音楽・回想モード全解放", "Unlock All CG & Gallery")
        )
        dialogBuilder()
            .setTitle(tr("常用作弊", "定番チート", "Common Cheats"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(JSONObject().put("r01AddGold", 10000), tr("所持金已增加 1 万", "所持金 +10,000 を適用", "Added 10,000 Gold"))
                    1 -> sendDohnaInGameAction(JSONObject().put("r01AddGold", 100000), tr("所持金已增加 10 万", "所持金 +100,000 を適用", "Added 100,000 Gold"))
                    2 -> confirmHighRiskAction(items[2]) {
                        sendDohnaInGameAction(JSONObject().put("r01Gold", 999999), tr("所持金已设为 999999", "所持金を999999に設定", "Gold set to 999,999"))
                    }
                    3 -> sendDohnaInGameAction(JSONObject().put("r01HealFull", true), tr("HP 已恢复满值", "HPを全回復しました", "HP fully healed"))
                    4 -> confirmHighRiskAction(items[4]) {
                        sendDohnaInGameAction(JSONObject().put("r01MaxChipCap", true), tr("芯片容量上限已拉满", "チップ容量を最大化しました", "Chip capacity maxed"))
                    }
                    5 -> confirmHighRiskAction(items[5]) {
                        sendDohnaInGameAction(
                            JSONObject()
                                .put("r01MaxLevelCap", 999)
                                .put("r01Level", 50)
                                .put("r01MaxHp", 999)
                                .put("r01Hp", 999)
                                .put("r01Luck", 99),
                            tr("兰斯超强化已生效", "ランス超強化を適用しました", "Rance super boosted")
                        )
                    }
                    6 -> confirmHighRiskAction(items[6], isGlobalSave = true) {
                        sendAction(
                            JSONObject().put("r01UnlockGallery", true),
                            tr("已解锁全部 CG 与鉴赏存档（重新进入鉴赏页生效）", "全CG・回想を解放しました", "Unlocked all CG & Gallery")
                        )
                    }
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showR01EditStatsDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val fields = listOf(
            Triple("r01Gold", tr("所持金 GOLD", "所持金 GOLD", "Gold"), j.optInt("gold", 0)),
            Triple("r01Level", tr("当前等级 Lv", "現在レベル Lv", "Level"), j.optInt("level", 1)),
            Triple("r01MaxLevelCap", tr("等级上限 MaxLv", "レベル上限", "Max Level Cap"), j.optInt("maxLevel", 10)),
            Triple("r01Exp", tr("经验值 EXP", "経験値 EXP", "EXP"), j.optInt("exp", 0)),
            Triple("r01Hp", tr("当前 HP", "現在 HP", "HP"), j.optInt("hp", 0)),
            Triple("r01MaxHp", tr("最大 HP", "最大 HP", "Max HP"), j.optInt("maxHp", 0)),
            Triple("r01Luck", tr("幸运 Luck", "運 Luck", "Luck"), j.optInt("luck", 0))
        )
        val neutralLabel = tr("芯片容量拉满并回血", "チップ最大・全回復", "Max Chips & Heal")
        showDohnaFormDialog(
            title = tr("数值与芯片编辑", "能力・チップ編集", "Edit Stats & Chips"),
            summary = tr(
                "第${j.optInt("day", 1)}天 · 芯片 手持 ${j.optInt("handChips", 0)}/${j.optInt("handChipCap", 0)} · 仓库 ${j.optInt("storageChips", 0)}/${j.optInt("storageChipCap", 0)}",
                "${j.optInt("day", 1)}日目 · チップ 手持 ${j.optInt("handChips", 0)}/${j.optInt("handChipCap", 0)} · 倉庫 ${j.optInt("storageChips", 0)}/${j.optInt("storageChipCap", 0)}",
                "Day ${j.optInt("day", 1)} · Hand ${j.optInt("handChips", 0)}/${j.optInt("handChipCap", 0)} · Box ${j.optInt("storageChips", 0)}/${j.optInt("storageChipCap", 0)}"
            ),
            fields = fields,
            prefillValues = true,
            neutralActionLabel = neutralLabel,
            onNeutralAction = {
                confirmHighRiskAction(neutralLabel) {
                    sendDohnaInGameAction(
                        JSONObject().put("r01MaxChipCap", true).put("r01HealFull", true),
                        tr("芯片上限已扩展并回满 HP", "チップ最大・HP全回復を適用", "Chips maxed & healed")
                    )
                }
            }
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val act = JSONObject()
            for ((k, v) in vals) act.put(k, v)
            sendDohnaInGameAction(act, tr("兰斯属性已更新", "ステータスを更新しました", "Stats updated"))
        }
    }

    private fun showR02LocksDialog() {
        val lockDefs = listOf(
            GameModifierBridge.LOCK_R02_ALLY_FULL_HP_SP to tr("我方全员满 HP / 满 SP", "味方HP・SP最大維持", "Party Full HP & SP"),
            GameModifierBridge.LOCK_R02_ONE_HIT_KILL to tr("敌方秒杀 · 一击必杀", "敵一撃撃破", "One-Hit Kill"),
            GameModifierBridge.LOCK_R02_INF_GOLD to tr("无限金钱 · 保底 888888", "所持金888888維持", "Infinite Gold"),
            GameModifierBridge.LOCK_R02_INF_ITEMS to tr("无限常用消耗道具 (全99/世界药9)", "消耗アイテム補充維持", "Infinite Consumable Items"),
            GameModifierBridge.LOCK_R02_NO_ENCOUNT to tr("禁止随机遇敌", "ランダムエンカウント無効", "Disable Random Encounters")
        )
        showBitmaskLocksDialog(
            lockDefs,
            GameModifierBridge.getSavedR02LockMask(activity)
        ) { GameModifierBridge.setSavedR02LockMask(activity, it) }
    }

    private fun showR02EncounterRateDialog() {
        val j = readLiveJson()
        val curRate = j.optInt("encountRate", 100)
        val curStep = j.optInt("encountStep", -1)
        val noEncLock = (GameModifierBridge.getSavedR02LockMask(activity) and GameModifierBridge.LOCK_R02_NO_ENCOUNT) != 0
        val title = if (curStep >= 0) {
            tr(
                "遇敌率调整 · 当前 ${curRate}% (计数 $curStep)",
                "エンカウント率 · 現在 ${curRate}% (歩数 $curStep)",
                "Encounter Rate · ${curRate}% (Step $curStep)"
            )
        } else {
            tr("遇敌率调整 · 当前 ${curRate}%", "エンカウント率 · 現在 ${curRate}%", "Encounter Rate · ${curRate}%")
        }
        val items = arrayOf(
            tr("0% 不遇敌", "0% エンカウントなし", "0% No Encounters"),
            tr("25% 极低遇敌", "25% 極低エンカウント", "25% Very Low Encounters"),
            tr("50% 遇敌减半", "50% エンカウント半減", "50% Half Encounters"),
            tr("100% 原版遇敌", "100% 通常エンカウント", "100% Normal Encounters"),
            tr("200% 双倍遇敌", "200% エンカウント2倍", "200% Double Encounters"),
            tr("清空遇敌计数", "エンカウント歩数リセット", "Clear Encounter Counter"),
            tr("下步立即遇敌", "次の一歩で即エンカウント", "Trigger Encounter Next Step")
        )
        val lockHint = if (noEncLock) {
            tr("（请关闭「禁止随机遇敌」生效）", "（「ランダムエンカウント無効」解除で有効）", " (disable No Encounters lock)")
        } else {
            ""
        }
        dialogBuilder()
            .setTitle(title)
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendAction(JSONObject().put("r02EncountRate", 0), tr("遇敌率已设为 0%（不遇敌）", "エンカウント率を 0% に設定", "Encounter rate set to 0%"))
                    1 -> sendAction(JSONObject().put("r02EncountRate", 25), tr("遇敌率已设为 25%$lockHint", "エンカウント率を 25% に設定$lockHint", "Encounter rate set to 25%$lockHint"))
                    2 -> sendAction(JSONObject().put("r02EncountRate", 50), tr("遇敌率已设为 50%$lockHint", "エンカウント率を 50% に設定$lockHint", "Encounter rate set to 50%$lockHint"))
                    3 -> sendAction(JSONObject().put("r02EncountRate", 100), tr("遇敌率已恢复 100%$lockHint", "エンカウント率を 100% に設定$lockHint", "Encounter rate set to 100%$lockHint"))
                    4 -> sendAction(JSONObject().put("r02EncountRate", 200), tr("遇敌率已设为 200%$lockHint", "エンカウント率を 200% に設定$lockHint", "Encounter rate set to 200%$lockHint"))
                    5 -> sendDohnaInGameAction(JSONObject().put("r02EncountClear", true), tr("遇敌计数已清空", "エンカウント歩数をリセットしました", "Encounter counter cleared"))
                    6 -> sendDohnaInGameAction(JSONObject().put("r02EncountTrigger", true), tr("下一步移动将立即遇敌$lockHint", "次の一歩でエンカウントします$lockHint", "Instant encounter armed$lockHint"))
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showR02CommonCheatsDialog() {
        val curRate = readLiveJson().optInt("encountRate", 100)
        val items = arrayOf(
            tr("所持金增加 1 万", "所持金 +10,000", "Add 10,000 Gold"),
            tr("所持金设为 999999", "所持金 999999", "Set Gold 999,999"),
            tr("补满回复与冒险道具 (99 / 9)", "消耗アイテム補充 (99 / 9)", "Refill Consumable Items"),
            tr("我方全员满 HP / 满 SP 恢复", "味方全員HP・SP全回復", "Full Heal Party HP & SP"),
            tr("全队超强化 · Lv50 HP999 SP200 全能力500", "全員超強化 · Lv50 能力500", "Super Boost All Party"),
            tr("遇敌率调整 (当前 ${curRate}%)…", "エンカウント率設定 (現在 ${curRate}%)…", "Encounter Rate (${curRate}%)…"),
            tr("清空遇敌计数", "エンカウント歩数リセット", "Clear Encounter Counter"),
            tr("下步立即遇敌", "次の一歩で即エンカウント", "Trigger Encounter Next Step"),
            tr("解锁全 CG / 回想模式", "CG・回想モード全解放", "Unlock All CG & Replay")
        )
        dialogBuilder()
            .setTitle(tr("常用作弊", "定番チート", "Common Cheats"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(JSONObject().put("r02AddGold", 10000), tr("所持金已增加 1 万", "所持金 +10,000 を適用", "Added 10,000 Gold"))
                    1 -> confirmHighRiskAction(items[1]) {
                        sendDohnaInGameAction(JSONObject().put("r02Gold", 999999), tr("所持金已设为 999999", "所持金を999999に設定", "Gold set to 999,999"))
                    }
                    2 -> confirmHighRiskAction(items[2]) {
                        sendDohnaInGameAction(JSONObject().put("r02SupplyItems", true), tr("冒险道具已补满", "アイテムを補充しました", "Items refilled"))
                    }
                    3 -> sendDohnaInGameAction(JSONObject().put("r02HealAll", true), tr("全员 HP/SP 已回满", "全員全回復しました", "Party healed"))
                    4 -> confirmHighRiskAction(items[4]) {
                        sendDohnaInGameAction(
                            JSONObject().put(
                                "r02CharEdit",
                                JSONObject().put("target", -1)
                                    .put("lv", 50).put("hp", 999).put("hpMax", 999)
                                    .put("sp", 200).put("spMax", 200)
                                    .put("atk", 500).put("def", 500).put("know", 500)
                                    .put("hit", 200).put("eva", 100).put("luck", 99)
                                    .put("fullHeal", true)
                            ),
                            tr("全队超强化已生效", "全員超強化を適用しました", "Party super boosted")
                        )
                    }
                    5 -> showR02EncounterRateDialog()
                    6 -> sendDohnaInGameAction(JSONObject().put("r02EncountClear", true), tr("遇敌计数已清空", "エンカウント歩数をリセットしました", "Encounter counter cleared"))
                    7 -> sendDohnaInGameAction(JSONObject().put("r02EncountTrigger", true), tr("下一步移动将立即遇敌", "次の一歩でエンカウントします", "Instant encounter armed"))
                    8 -> confirmHighRiskAction(items[8], isGlobalSave = true) {
                        sendAction(
                            JSONObject().put("r02UnlockGallery", true),
                            tr("已解锁全 CG 与回想模式（重新进入标题鉴赏生效）", "全CG・回想を解放しました", "Unlocked all CG & Replay")
                        )
                    }
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showR02EditResourcesDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val fields = listOf(
            Triple("r02Gold", tr("所持金 GOLD", "所持金 GOLD", "Gold"), j.optInt("gold", 0)),
            Triple("r02Karma", tr("因果律 Karma", "カルマ Karma", "Karma"), j.optInt("karma", 0))
        )
        val neutralLabel = tr("补满道具并回血", "アイテム補充・全回復", "Refill Items & Heal")
        showDohnaFormDialog(
            title = tr("金币与因果律", "所持金・カルマ変更", "Gold & Karma"),
            summary = tr(
                "世界药 ${j.optInt("worldDrug", 0)} · 回城树 ${j.optInt("returnTree", 0)} · 伤药 ${j.optInt("potion", 0)} · 光玉 ${j.optInt("light", 0)} · 绳 ${j.optInt("rope", 0)}",
                "世界薬 ${j.optInt("worldDrug", 0)} · 帰還樹 ${j.optInt("returnTree", 0)} · 薬 ${j.optInt("potion", 0)}",
                "Elixir ${j.optInt("worldDrug", 0)} · Tree ${j.optInt("returnTree", 0)} · Potion ${j.optInt("potion", 0)}"
            ),
            fields = fields,
            prefillValues = true,
            neutralActionLabel = neutralLabel,
            onNeutralAction = {
                confirmHighRiskAction(neutralLabel) {
                    sendDohnaInGameAction(
                        JSONObject().put("r02SupplyItems", true).put("r02HealAll", true),
                        tr("道具已补满且全员满状态", "アイテム補充・全回復を適用", "Items refilled & healed")
                    )
                }
            }
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val act = JSONObject()
            for ((k, v) in vals) act.put(k, v)
            sendDohnaInGameAction(act, tr("资源修改已生效", "資源を更新しました", "Resources updated"))
        }
    }

    private fun showR02SelectCharDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val arr = j.optJSONArray("r02Characters")
        if (arr == null || arr.length() == 0) {
            Toast.makeText(activity, tr("暂无角色数据", "キャラデータなし", "No characters"), Toast.LENGTH_SHORT).show()
            return
        }
        val options = mutableListOf<Triple<Int, JSONObject?, String>>()
        options.add(Triple(-1, null, tr("批量：全部在籍角色", "一括：味方全員", "Batch: All Party")))
        for (i in 0 until arr.length()) {
            val c = arr.optJSONObject(i) ?: continue
            val idx = c.optInt("index", -1)
            val name = c.optString("name", "#$idx")
            val lv = c.optInt("lv", 1)
            val hp = c.optInt("hp", 0)
            val hpMax = c.optInt("hpMax", 0)
            val sp = c.optInt("sp", 0)
            val spMax = c.optInt("spMax", 0)
            val atk = c.optInt("atk", 0)
            options.add(Triple(idx, c, "$name · Lv$lv · HP $hp/$hpMax · SP $sp/$spMax · 攻$atk"))
        }
        dialogBuilder()
            .setTitle(tr("角色属性", "キャラ編集", "Characters"))
            .setItems(options.map { it.third }.toTypedArray()) { _, which ->
                val chosen = options.getOrNull(which) ?: return@setItems
                showR02EditCharDialog(chosen.first, chosen.second, chosen.third)
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showR02EditCharDialog(target: Int, c: JSONObject?, title: String) {
        val single = c != null
        val fields = listOf(
            Triple("lv", tr("等级 Lv", "レベル Lv", "Level"), c?.optInt("lv", 1) ?: 50),
            Triple("exp", tr("经验值 EXP", "経験値 EXP", "EXP"), c?.optInt("exp", 0) ?: 99999),
            Triple("hp", tr("当前 HP", "現在 HP", "HP"), c?.optInt("hp", 100) ?: 999),
            Triple("hpMax", tr("最大 HP", "最大 HP", "Max HP"), c?.optInt("hpMax", 100) ?: 999),
            Triple("sp", tr("当前 SP", "現在 SP", "SP"), c?.optInt("sp", 20) ?: 200),
            Triple("spMax", tr("最大 SP", "最大 SP", "Max SP"), c?.optInt("spMax", 20) ?: 200),
            Triple("atk", tr("攻击力 ATK", "攻撃力 ATK", "ATK"), c?.optInt("atk", 10) ?: 500),
            Triple("def", tr("防御力 DEF", "防御力 DEF", "DEF"), c?.optInt("def", 10) ?: 500),
            Triple("know", tr("魔力知性 Know", "魔力・知識", "Know"), c?.optInt("know", 10) ?: 500),
            Triple("hit", tr("命中 Hit", "命中", "Hit"), c?.optInt("hit", 10) ?: 200),
            Triple("eva", tr("回避 Eva", "回避", "Eva"), c?.optInt("eva", 10) ?: 100),
            Triple("luck", tr("幸运 Luck", "運", "Luck"), c?.optInt("luck", 10) ?: 99)
        )
        val neutralLabel = tr("一键强化并回满", "最大強化・全回復", "Max Boost & Heal")
        showDohnaFormDialog(
            title = title,
            summary = if (c != null) {
                tr("槽位 #${c.optInt("index", target)}", "枠 #${c.optInt("index", target)}", "Slot #${c.optInt("index", target)}")
            } else {
                tr("留空的项保持原值不变", "空欄の項目は変更しません", "Leave blank to keep value")
            },
            fields = fields,
            prefillValues = single,
            neutralActionLabel = neutralLabel,
            onNeutralAction = {
                confirmHighRiskAction("$title · $neutralLabel") {
                    val boost = JSONObject().apply {
                        put("target", target)
                        put("lv", 50)
                        put("hp", 999)
                        put("hpMax", 999)
                        put("sp", 200)
                        put("spMax", 200)
                        put("atk", 500)
                        put("def", 500)
                        put("know", 500)
                        put("hit", 200)
                        put("eva", 100)
                        put("luck", 99)
                        put("fullHeal", true)
                    }
                    sendDohnaInGameAction(
                        JSONObject().put("r02CharEdit", boost),
                        tr("角色强化已生效", "キャラを強化しました", "Character boosted")
                    )
                }
            }
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val ce = JSONObject().put("target", target)
            for ((k, v) in vals) ce.put(k, v)
            val apply: () -> Unit = {
                sendDohnaInGameAction(
                    JSONObject().put("r02CharEdit", ce),
                    tr("角色属性已更新", "ステータスを更新しました", "Character updated")
                )
            }
            if (target < 0) {
                confirmHighRiskAction(title, onConfirm = apply)
            } else {
                apply()
            }
        }
    }

    private fun showR03LocksDialog() {
        val lockDefs = listOf(
            GameModifierBridge.LOCK_R03_HP to tr("无限体力 · 我方全员 HP 不减", "味方HP減らない", "Party Infinite HP"),
            GameModifierBridge.LOCK_R03_NO_CD to tr("技能零冷却 · 无回合 CD 与全队 CD", "スキルCT0", "Zero Skill Cooldown"),
            GameModifierBridge.LOCK_R03_INF_ITEMS to tr("无限道具 · 消耗与露营道具不减", "アイテム減らない", "Infinite Items"),
            GameModifierBridge.LOCK_R03_DROP_100 to tr("战利品 100% 掉落", "ドロップ率100%", "100% Item Drop"),
            GameModifierBridge.LOCK_R03_ONE_HIT_KILL to tr("敌方秒杀 · 战斗一击必杀", "敵一撃撃破", "One-Hit Kill")
        )
        showBitmaskLocksDialog(
            lockDefs,
            GameModifierBridge.getSavedR03LockMask(activity)
        ) { GameModifierBridge.setSavedR03LockMask(activity, it) }
    }

    private fun showR03CommonCheatsDialog() {
        val items = arrayOf(
            tr("所持金增加 1 万", "所持金 +10,000", "Add 10,000 Gold"),
            tr("所持金增加 10 万", "所持金 +100,000", "Add 100,000 Gold"),
            tr("所持金设为 9999999", "所持金 9999999", "Set Gold 9,999,999"),
            tr("全队回满 HP 并清零技能冷却", "全員HP全回復・CT0", "Full Heal & Clear Cooldowns"),
            tr("已入队全员经验值拉满 (满级)", "経験値カンスト・最大レベル化", "Max All Party EXP"),
            tr("已入队全员超强化 · HP9999 Lv99 全能力999", "全員超強化 · HP9999 能力999", "Super Boost All Party")
        )
        dialogBuilder()
            .setTitle(tr("常用作弊", "定番チート", "Common Cheats"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(JSONObject().put("r03AddGold", 10000), tr("所持金已增加 1 万", "所持金 +10,000 を適用", "Added 10,000 Gold"))
                    1 -> sendDohnaInGameAction(JSONObject().put("r03AddGold", 100000), tr("所持金已增加 10 万", "所持金 +100,000 を適用", "Added 100,000 Gold"))
                    2 -> confirmHighRiskAction(items[2]) {
                        sendDohnaInGameAction(JSONObject().put("r03Gold", 9999999), tr("所持金已设为 9999999", "所持金を9999999に設定", "Gold set to 9,999,999"))
                    }
                    3 -> sendDohnaInGameAction(JSONObject().put("r03HealAllParty", true), tr("已回满 HP 并清零冷却", "全回復・CT0を適用", "Party healed & CDs cleared"))
                    4 -> confirmHighRiskAction(items[4]) {
                        sendDohnaInGameAction(JSONObject().put("r03MaxAllExp", true), tr("全员经验值已拉满", "経験値をカンストしました", "Max EXP applied"))
                    }
                    5 -> confirmHighRiskAction(items[5]) {
                        sendDohnaInGameAction(
                            JSONObject().put(
                                "r03CharEdit",
                                JSONObject().put("target", -1).put("hp", 9999).put("hpMax", 9999)
                                    .put("lv", 99).put("str", 999).put("mind", 999).put("dex", 999)
                            ),
                            tr("已入队全员超强化完成", "全員超強化を適用しました", "Party super boosted")
                        )
                    }
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showR03EditGoldDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val fields = listOf(Triple("r03Gold", tr("所持金 GOLD", "所持金 GOLD", "Gold"), j.optInt("gold", 0)))
        showDohnaFormDialog(
            title = tr("修改所持金", "所持金変更", "Edit Gold"),
            summary = tr("当前全队冷却：${j.optInt("partyCoolTime", 0)}", "全体CT：${j.optInt("partyCoolTime", 0)}", "Party CD: ${j.optInt("partyCoolTime", 0)}"),
            fields = fields,
            prefillValues = true
        ) { vals ->
            vals["r03Gold"]?.let { g ->
                sendDohnaInGameAction(JSONObject().put("r03Gold", g), tr("所持金已修改", "所持金を変更しました", "Gold updated"))
            }
        }
    }

    private fun showR03SelectCharDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val arr = j.optJSONArray("r03Characters")
        if (arr == null || arr.length() == 0) {
            Toast.makeText(activity, tr("暂无已入队角色", "加入キャラなし", "No joined characters"), Toast.LENGTH_SHORT).show()
            return
        }
        val options = mutableListOf<Triple<Int, JSONObject?, String>>()
        options.add(Triple(-1, null, tr("批量：全部已入队成员", "一括：加入済み全員", "Batch: Joined Party")))
        for (i in 0 until arr.length()) {
            val c = arr.optJSONObject(i) ?: continue
            val idx = c.optInt("index", -1)
            val name = c.optString("name", "#$idx")
            val lv = c.optInt("lv", 1)
            val lvMax = c.optInt("lvMax", 1)
            val hp = c.optInt("hp", 0)
            val hpMax = c.optInt("hpMax", 0)
            val str = c.optInt("str", 0)
            val mind = c.optInt("mind", 0)
            val dex = c.optInt("dex", 0)
            options.add(Triple(idx, c, "$name · Lv$lv/$lvMax · HP $hp/$hpMax · 攻$str 精$mind 敏$dex"))
        }
        dialogBuilder()
            .setTitle(tr("角色属性", "キャラ編集", "Characters"))
            .setItems(options.map { it.third }.toTypedArray()) { _, which ->
                val chosen = options.getOrNull(which) ?: return@setItems
                showR03EditCharDialog(chosen.first, chosen.second, chosen.third)
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showR03EditCharDialog(target: Int, c: JSONObject?, title: String) {
        val single = c != null
        val fields = listOf(
            Triple("hp", tr("当前 HP", "現在 HP", "HP"), c?.optInt("hp", 100) ?: 9999),
            Triple("hpMax", tr("最大 HP", "最大 HP", "Max HP"), c?.optInt("hpMax", 100) ?: 9999),
            Triple("lv", tr("等级 Lv", "レベル Lv", "Level"), c?.optInt("lv", 1) ?: 99),
            Triple("exp", tr("经验值 EXP", "経験値 EXP", "EXP"), c?.optInt("exp", 0) ?: 9999999),
            Triple("str", tr("物理 Str", "物理 Str", "STR"), c?.optInt("str", 10) ?: 999),
            Triple("mind", tr("魔法 Mind", "魔法 Mind", "MIND"), c?.optInt("mind", 10) ?: 999),
            Triple("dex", tr("灵巧 Dex", "器用 Dex", "DEX"), c?.optInt("dex", 10) ?: 999)
        )
        val neutralLabel = tr("一键强化", "最大強化", "Max Boost")
        showDohnaFormDialog(
            title = title,
            summary = if (single) {
                tr("等级上限：Lv${c!!.optInt("lvMax", 40)}", "レベル上限：Lv${c.optInt("lvMax", 40)}", "Level Cap: Lv${c.optInt("lvMax", 40)}")
            } else {
                tr("留空的项保持原值不变", "空欄の項目は変更しません", "Leave blank to keep value")
            },
            fields = fields,
            prefillValues = single,
            neutralActionLabel = neutralLabel,
            onNeutralAction = {
                confirmHighRiskAction("$title · $neutralLabel") {
                    val boost = JSONObject().apply {
                        put("target", target)
                        put("hp", 9999)
                        put("hpMax", 9999)
                        put("lv", 99)
                        put("str", 999)
                        put("mind", 999)
                        put("dex", 999)
                    }
                    sendDohnaInGameAction(
                        JSONObject().put("r03CharEdit", boost),
                        tr("角色强化已生效", "キャラを強化しました", "Character boosted")
                    )
                }
            }
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val ce = JSONObject().put("target", target)
            for ((k, v) in vals) ce.put(k, v)
            val apply: () -> Unit = {
                sendDohnaInGameAction(
                    JSONObject().put("r03CharEdit", ce),
                    tr("角色属性已更新", "ステータスを更新しました", "Character updated")
                )
            }
            if (target < 0) {
                confirmHighRiskAction(title, onConfirm = apply)
            } else {
                apply()
            }
        }
    }

    private fun showR08LocksDialog() {
        val lockDefs = listOf(
            GameModifierBridge.LOCK_R08_ALLY_FULL_HP to tr("无限体力 · 我方全员满 HP", "味方HP最大維持", "Party Full HP"),
            GameModifierBridge.LOCK_R08_ONE_HIT_KILL to tr("敌方秒杀 · 一击必杀", "敵一撃撃破", "One-Hit Kill"),
            GameModifierBridge.LOCK_R08_INF_SKILLS to tr("无限技能 · 使用次数不减", "スキル回数無限", "Infinite Skills"),
            GameModifierBridge.LOCK_R08_MAGNUM_MAX to tr("魔剑蓄力 · 万能威力 MAX", "マグナム力最大", "Magnum Force Max"),
            GameModifierBridge.LOCK_R08_INF_GOLD to tr("无限金钱 · 保底 9999999", "所持金無限", "Infinite Gold"),
            GameModifierBridge.LOCK_R08_NO_ENCOUNT to tr("遇敌率不变 · 禁止随机遇敌", "エンカウント無し", "No Random Encounters")
        )
        showBitmaskLocksDialog(
            lockDefs,
            GameModifierBridge.getSavedR08LockMask(activity)
        ) { GameModifierBridge.setSavedR08LockMask(activity, it) }
    }

    private fun showR08CommonCheatsDialog() {
        val items = arrayOf(
            tr("所持金增加 1 万", "所持金 +10,000", "Add 10,000 Gold"),
            tr("所持金增加 10 万", "所持金 +100,000", "Add 100,000 Gold"),
            tr("所持金设为 9999999", "所持金 9999999", "Set Gold 9,999,999"),
            tr("全队回满 HP 并刷新技能次数", "全員HP・スキル回数全回復", "Heal Party & Refresh Skills"),
            tr("魔剑蓄力设为当前上限 MAX", "マグナム力を最大に設定", "Max Magnum Force"),
            tr("已入队全员超强化 · HP9999 Lv99 全能力999", "全員超強化 · HP9999 能力999", "Super Boost All Party")
        )
        dialogBuilder()
            .setTitle(tr("常用作弊", "定番チート", "Common Cheats"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(JSONObject().put("r08AddGold", 10000), tr("所持金已增加 1 万", "所持金 +10,000 を適用", "Added 10,000 Gold"))
                    1 -> sendDohnaInGameAction(JSONObject().put("r08AddGold", 100000), tr("所持金已增加 10 万", "所持金 +100,000 を適用", "Added 100,000 Gold"))
                    2 -> confirmHighRiskAction(items[2]) {
                        sendDohnaInGameAction(JSONObject().put("r08Gold", 9999999), tr("所持金已设为 9999999", "所持金を9999999に設定", "Gold set to 9,999,999"))
                    }
                    3 -> sendDohnaInGameAction(JSONObject().put("r08HealAllParty", true), tr("全队已回满并刷新技能", "全回復・スキル回復を適用", "Party healed & refreshed"))
                    4 -> sendDohnaInGameAction(JSONObject().put("r08MagnumMax", true), tr("魔剑蓄力已设为最大", "マグナム力を最大にしました", "Magnum Force maxed"))
                    5 -> confirmHighRiskAction(items[5]) {
                        sendDohnaInGameAction(
                            JSONObject().put(
                                "r08CharEdit",
                                JSONObject().put("target", -1).put("hp", 9999).put("hpMax", 9999)
                                    .put("lv", 99).put("atk", 999).put("mag", 999)
                                    .put("def", 999).put("res", 999).put("spd", 999)
                                    .put("hit", 999).put("eva", 99).put("crt", 100)
                                    .put("skillPts", 99).put("fullHeal", true)
                            ),
                            tr("已入队全员超强化完成", "全員超強化を適用しました", "Party super boosted")
                        )
                    }
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showR08EditResourcesDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val fields = listOf(
            Triple("r08Gold", tr("所持金 GOLD", "所持金 GOLD", "Gold"), j.optInt("gold", 0)),
            Triple("r08Fame", tr("当前声望 Fame", "名声", "Fame"), j.optInt("fame", 0)),
            Triple("r08FameMax", tr("声望上限 FameMax", "名声上限", "Fame Max"), j.optInt("fameMax", 0))
        )
        showDohnaFormDialog(
            title = tr("金钱与声望", "所持金・名声", "Gold & Fame"),
            summary = tr("当前魔剑：${j.optInt("magnum", 0)}/${j.optInt("magnumMax", 0)}", "マグナム：${j.optInt("magnum", 0)}/${j.optInt("magnumMax", 0)}", "Magnum: ${j.optInt("magnum", 0)}/${j.optInt("magnumMax", 0)}"),
            fields = fields,
            prefillValues = true
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val act = JSONObject()
            for ((k, v) in vals) act.put(k, v)
            sendDohnaInGameAction(act, tr("资源修改已生效", "資源を更新しました", "Resources updated"))
        }
    }

    private fun showR08SelectCharDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val arr = j.optJSONArray("r08Characters")
        if (arr == null || arr.length() == 0) {
            Toast.makeText(activity, tr("暂无我方角色数据", "味方キャラデータなし", "No party characters"), Toast.LENGTH_SHORT).show()
            return
        }
        val options = mutableListOf<Triple<Int, JSONObject?, String>>()
        options.add(Triple(-1, null, tr("批量：全部我方角色", "一括：味方全員", "Batch: All Allies")))
        for (i in 0 until arr.length()) {
            val c = arr.optJSONObject(i) ?: continue
            val idx = c.optInt("index", -1)
            val name = c.optString("name", "#$idx")
            val lv = c.optInt("lv", 1)
            val hp = c.optInt("hp", 0)
            val hpMax = c.optInt("hpMax", 0)
            val atk = c.optInt("atk", 0)
            val mag = c.optInt("mag", 0)
            val tag = if (c.optBoolean("inParty", false)) tr("出战", "出撃", "Party") else tr("待命", "待機", "Wait")
            options.add(Triple(idx, c, "[$tag] $name · Lv$lv · HP $hp/$hpMax · 物$atk 魔$mag"))
        }
        dialogBuilder()
            .setTitle(tr("角色属性", "キャラ編集", "Characters"))
            .setItems(options.map { it.third }.toTypedArray()) { _, which ->
                val chosen = options.getOrNull(which) ?: return@setItems
                showR08EditCharDialog(chosen.first, chosen.second, chosen.third)
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showR08EditCharDialog(target: Int, c: JSONObject?, title: String) {
        val single = c != null
        val fields = listOf(
            Triple("hp", tr("当前 HP", "現在 HP", "HP"), c?.optInt("hp", 100) ?: 9999),
            Triple("hpMax", tr("最大 HP", "最大 HP", "Max HP"), c?.optInt("hpMax", 100) ?: 9999),
            Triple("lv", tr("等级 Lv", "レベル Lv", "Level"), c?.optInt("lv", 1) ?: 99),
            Triple("lvMax", tr("等级上限 LvMax", "レベル上限", "Level Cap"), c?.optInt("lvMax", 50) ?: 99),
            Triple("exp", tr("经验值 EXP", "経験値 EXP", "EXP"), c?.optInt("exp", 0) ?: 999999),
            Triple("atk", tr("攻击力 ATK", "攻撃力", "ATK"), c?.optInt("atk", 10) ?: 999),
            Triple("mag", tr("魔法力 MAG", "魔力", "MAG"), c?.optInt("mag", 0) ?: 999),
            Triple("def", tr("物理防御 DEF", "防御力", "DEF"), c?.optInt("def", 10) ?: 999),
            Triple("res", tr("魔法防御 RES", "魔防", "RES"), c?.optInt("res", 10) ?: 999),
            Triple("spd", tr("速度 SPD", "速度", "SPD"), c?.optInt("spd", 10) ?: 999),
            Triple("hit", tr("命中率 HIT", "命中", "HIT"), c?.optInt("hit", 100) ?: 999),
            Triple("eva", tr("回避率 EVA", "回避", "EVA"), c?.optInt("eva", 0) ?: 99),
            Triple("crt", tr("必杀率 CRT", "必殺", "CRT"), c?.optInt("crt", 0) ?: 100),
            Triple("skillPts", tr("技能点 SkillP", "スキルP", "Skill Pts"), c?.optInt("skillPts", 0) ?: 99)
        )
        val neutralLabel = tr("一键强化并回满", "最大強化・全回復", "Max Boost & Heal")
        showDohnaFormDialog(
            title = title,
            summary = if (single) {
                tr("角色编号 #${c!!.optInt("charaNo", 0)}", "キャラNo.${c.optInt("charaNo", 0)}", "Chara #${c.optInt("charaNo", 0)}")
            } else {
                tr("留空的项保持原值不变", "空欄の項目は変更しません", "Leave blank to keep value")
            },
            fields = fields,
            prefillValues = single,
            neutralActionLabel = neutralLabel,
            onNeutralAction = {
                confirmHighRiskAction("$title · $neutralLabel") {
                    val boost = JSONObject().apply {
                        put("target", target)
                        put("hp", 9999)
                        put("hpMax", 9999)
                        put("lv", 99)
                        put("atk", 999)
                        put("mag", 999)
                        put("def", 999)
                        put("res", 999)
                        put("spd", 999)
                        put("hit", 999)
                        put("eva", 99)
                        put("crt", 100)
                        put("skillPts", 99)
                        put("fullHeal", true)
                    }
                    sendDohnaInGameAction(
                        JSONObject().put("r08CharEdit", boost),
                        tr("角色强化已生效", "キャラを強化しました", "Character boosted")
                    )
                }
            }
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val ce = JSONObject().put("target", target)
            for ((k, v) in vals) ce.put(k, v)
            val apply: () -> Unit = {
                sendDohnaInGameAction(
                    JSONObject().put("r08CharEdit", ce),
                    tr("角色属性已更新", "ステータスを更新しました", "Character updated")
                )
            }
            if (target < 0) {
                confirmHighRiskAction(title, onConfirm = apply)
            } else {
                apply()
            }
        }
    }

    private fun showR09LocksDialog() {
        val lockDefs = listOf(
            GameModifierBridge.LOCK_R09_ALLY_GOD to tr("无限防御 · 我方全员无伤满血", "味方無敵・HP最大", "Party God Mode & Full HP"),
            GameModifierBridge.LOCK_R09_ONE_HIT_KILL to tr("敌方秒杀 · 一击必杀", "敵一撃撃破", "One-Hit Kill"),
            GameModifierBridge.LOCK_R09_INF_ACTION to tr("无限行动 · 回合不消耗行动", "無限行動", "Infinite Actions"),
            GameModifierBridge.LOCK_R09_DROP_100 to tr("金币必掉 · 战利金币高额掉落", "所持金ドロップ最大", "Max Gold Drop"),
            GameModifierBridge.LOCK_R09_INF_RESOURCES to tr("无限资源 · 金币与圣魔点保底", "資源無限維持", "Infinite Gold & Seima")
        )
        showBitmaskLocksDialog(
            lockDefs,
            GameModifierBridge.getSavedR09LockMask(activity)
        ) { GameModifierBridge.setSavedR09LockMask(activity, it) }
    }

    private fun showR09CommonCheatsDialog() {
        val items = arrayOf(
            tr("军资金增加 1 万", "軍資金 +10,000", "Add 10,000 Gold"),
            tr("军资金设为 999999", "軍資金 999999", "Set Gold 999,999"),
            tr("圣魔点 9999 / 圣魔石 999", "聖魔P 9999 / 聖魔石 999", "Seima Pt 9999 & Stone 999"),
            tr("全军回满 HP 与全部护盾", "全員HP・防壁全回復", "Heal Party HP & Shields"),
            tr("全员技能强化全部拉满 MAX", "全員スキル強化 MAX", "Max All Skill Upgrades"),
            tr("全员超强化 · HP9999 破坏力9999 移动12", "全員超強化 · HP9999 移動12", "Super Boost All Characters")
        )
        dialogBuilder()
            .setTitle(tr("常用作弊", "定番チート", "Common Cheats"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(JSONObject().put("r09AddGold", 10000), tr("军资金已增加 1 万", "軍資金 +10,000 を適用", "Added 10,000 Gold"))
                    1 -> confirmHighRiskAction(items[1]) {
                        sendDohnaInGameAction(JSONObject().put("r09Gold", 999999), tr("军资金已设为 999999", "軍資金を999999に設定", "Gold set to 999,999"))
                    }
                    2 -> confirmHighRiskAction(items[2]) {
                        sendDohnaInGameAction(
                            JSONObject().put("r09SeimaPoint", 9999).put("r09SeimaStone", 999),
                            tr("圣魔点与圣魔石已拉满", "聖魔ポイント・聖魔石を設定しました", "Seima maxed")
                        )
                    }
                    3 -> sendDohnaInGameAction(JSONObject().put("r09HealAllParty", true), tr("全军生命与护盾已回满", "全員全回復しました", "Party healed"))
                    4 -> confirmHighRiskAction(items[4]) {
                        sendDohnaInGameAction(JSONObject().put("r09MaxAllSkillUp", true), tr("全员技能强化已拉满", "全員のスキル強化を最大にしました", "All skill upgrades maxed"))
                    }
                    5 -> confirmHighRiskAction(items[5]) {
                        sendDohnaInGameAction(
                            JSONObject().put(
                                "r09CharEdit",
                                JSONObject().put("target", -1).put("hp", 9999).put("hpMax", 9999)
                                    .put("atkMin", 5000).put("atkMax", 9999).put("magic", 9999)
                                    .put("resist", 999).put("move", 12).put("critical", 100)
                                    .put("speed", 999).put("evadeMax", 999).put("fendMax", 999)
                                    .put("armoredMax", 999).put("fullHeal", true)
                            ),
                            tr("全员超强化完成", "全員超強化を適用しました", "Party super boosted")
                        )
                    }
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showR09EditResourcesDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val fields = listOf(
            Triple("r09Gold", tr("军资金 GOLD", "軍資金 GOLD", "Gold"), j.optInt("gold", 0)),
            Triple("r09SeimaPoint", tr("圣魔点数 SeimaPt", "聖魔ポイント", "Seima Points"), j.optInt("seimaPoint", 0)),
            Triple("r09SeimaStone", tr("圣魔石 SeimaStone", "聖魔石", "Seima Stones"), j.optInt("seimaStone", 0))
        )
        showDohnaFormDialog(
            title = tr("金钱与圣魔点", "所持金・聖魔", "Gold & Seima"),
            summary = tr("已加载角色 ${j.optInt("r09CharaCount", 0)} 名", "ロード済みキャラ ${j.optInt("r09CharaCount", 0)} 人", "Characters: ${j.optInt("r09CharaCount", 0)}"),
            fields = fields,
            prefillValues = true
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val act = JSONObject()
            for ((k, v) in vals) act.put(k, v)
            sendDohnaInGameAction(act, tr("资源修改已生效", "資源を更新しました", "Resources updated"))
        }
    }

    private fun showR09SelectCharDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val arr = j.optJSONArray("r09Characters")
        if (arr == null || arr.length() == 0) {
            Toast.makeText(activity, tr("暂无角色数据", "キャラデータなし", "No character data"), Toast.LENGTH_SHORT).show()
            return
        }
        val options = mutableListOf<Triple<Int, JSONObject?, String>>()
        options.add(Triple(-1, null, tr("批量：全部角色", "一括：全キャラ", "Batch: All Characters")))
        for (i in 0 until arr.length()) {
            val c = arr.optJSONObject(i) ?: continue
            val idx = c.optInt("index", -1)
            val name = c.optString("name", "#$idx")
            val hp = c.optInt("hp", 0)
            val hpMax = c.optInt("hpMax", 0)
            val atkMin = c.optInt("atkMin", 0)
            val atkMax = c.optInt("atkMax", 0)
            val move = c.optInt("move", 0)
            options.add(Triple(idx, c, "$name · HP $hp/$hpMax · 破坏$atkMin~$atkMax · 移$move"))
        }
        dialogBuilder()
            .setTitle(tr("角色属性", "キャラ編集", "Characters"))
            .setItems(options.map { it.third }.toTypedArray()) { _, which ->
                val chosen = options.getOrNull(which) ?: return@setItems
                showR09EditCharDialog(chosen.first, chosen.second, chosen.third)
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showR09EditCharDialog(target: Int, c: JSONObject?, title: String) {
        val single = c != null
        val fields = listOf(
            Triple("hp", tr("当前 HP", "現在 HP", "HP"), c?.optInt("hp", 100) ?: 9999),
            Triple("hpMax", tr("最大 HP", "最大 HP", "Max HP"), c?.optInt("hpMax", 100) ?: 9999),
            Triple("atkMin", tr("最小破坏力", "最小破壊力", "Min ATK"), c?.optInt("atkMin", 50) ?: 5000),
            Triple("atkMax", tr("最大破坏力", "最大破壊力", "Max ATK"), c?.optInt("atkMax", 100) ?: 9999),
            Triple("magic", tr("魔法力", "魔法力", "Magic"), c?.optInt("magic", 0) ?: 9999),
            Triple("resist", tr("异常耐性", "状態耐性", "Resist"), c?.optInt("resist", 0) ?: 999),
            Triple("move", tr("移动力", "移動力", "Move"), c?.optInt("move", 4) ?: 12),
            Triple("range", tr("射程", "射程", "Range"), c?.optInt("range", 1) ?: 8),
            Triple("critical", tr("必杀率", "クリティカル", "Critical"), c?.optInt("critical", 0) ?: 100),
            Triple("speed", tr("行动速度", "行動速度", "Speed"), c?.optInt("speed", 10) ?: 999),
            Triple("evadeMax", tr("回避计数上限", "見切り上限", "Evade Max"), c?.optInt("evadeMax", 0) ?: 999),
            Triple("fendMax", tr("招架计数上限", "弾き上限", "Fend Max"), c?.optInt("fendMax", 0) ?: 999),
            Triple("armoredMax", tr("装甲计数上限", "装甲上限", "Armored Max"), c?.optInt("armoredMax", 0) ?: 999),
            Triple("skillBonus", tr("技能强化点", "スキル強化P", "Skill Bonus"), c?.optInt("skillBonus", 0) ?: 9999)
        )
        val neutralLabel = tr("一键强化并回满", "最大強化・全回復", "Max Boost & Heal")
        showDohnaFormDialog(
            title = title,
            summary = if (single) {
                tr("角色ID #${c!!.optInt("charaId", 0)}", "キャラID #${c.optInt("charaId", 0)}", "CharaID #${c.optInt("charaId", 0)}")
            } else {
                tr("留空的项保持原值不变", "空欄の項目は変更しません", "Leave blank to keep value")
            },
            fields = fields,
            prefillValues = single,
            neutralActionLabel = neutralLabel,
            onNeutralAction = {
                confirmHighRiskAction("$title · $neutralLabel") {
                    val boost = JSONObject().apply {
                        put("target", target)
                        put("hp", 9999)
                        put("hpMax", 9999)
                        put("atkMin", 5000)
                        put("atkMax", 9999)
                        put("magic", 9999)
                        put("resist", 999)
                        put("move", 12)
                        put("critical", 100)
                        put("speed", 999)
                        put("evadeMax", 999)
                        put("fendMax", 999)
                        put("armoredMax", 999)
                        put("fullHeal", true)
                    }
                    sendDohnaInGameAction(
                        JSONObject().put("r09CharEdit", boost),
                        tr("角色强化已生效", "キャラを強化しました", "Character boosted")
                    )
                }
            }
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val ce = JSONObject().put("target", target)
            for ((k, v) in vals) ce.put(k, v)
            val apply: () -> Unit = {
                sendDohnaInGameAction(
                    JSONObject().put("r09CharEdit", ce),
                    tr("角色属性已更新", "ステータスを更新しました", "Character updated")
                )
            }
            if (target < 0) {
                confirmHighRiskAction(title, onConfirm = apply)
            } else {
                apply()
            }
        }
    }

    private fun showEvenicleSelectCharDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(activity, tr("请先进入游戏", "先にゲームを開始してください", "Start game first"), Toast.LENGTH_SHORT).show()
            return
        }
        val charsArr = j.optJSONArray("evCharacters") ?: org.json.JSONArray()
        val entries = mutableListOf<Triple<Int, JSONObject?, String>>()
        entries.add(Triple(-1, null, tr("所有出战角色 批量修改", "出撃キャラ全員 一括編集", "All Active Party Batch Edit")))
        entries.add(Triple(-2, null, tr("全部角色 批量修改", "全キャラ 一括編集", "All Characters Batch Edit")))
        for (i in 0 until charsArr.length()) {
            val c = charsArr.optJSONObject(i) ?: continue
            val idx = c.optInt("index", i)
            val nm = c.optString("name", "#$idx")
            val lv = c.optInt("lv", 1)
            val hp = c.optInt("hp", 0)
            val hpMax = c.optInt("hpMax", 0)
            val atk = c.optInt("atk", 0)
            val tag = if (c.optBoolean("inParty", false)) {
                tr("出战", "出撃", "Party")
            } else {
                tr("待命", "控え", "Reserve")
            }
            entries.add(Triple(idx, c, "[$tag] $nm · Lv$lv · HP:$hp/$hpMax · ATK:$atk"))
        }
        val labels = entries.map { it.third }.toTypedArray()
        dialogBuilder()
            .setTitle(tr("选择要修改的角色", "編集するキャラを選択", "Select Character"))
            .setItems(labels) { _, which ->
                val chosen = entries[which]
                showEvenicleEditCharDialog(chosen.first, chosen.second, chosen.third)
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showEvenicleEditCharDialog(target: Int, c: JSONObject?, labelTitle: String) {
        val isBatch = target < 0
        val title = if (isBatch) {
            labelTitle
        } else {
            val nm = c?.optString("name", "#$target") ?: "#$target"
            tr("修改属性 · $nm", "ステータス編集 · $nm", "Edit · $nm")
        }
        val fields = listOf(
            Triple("lv", tr("等级 Lv", "レベル Lv", "Level"), c?.optInt("lv", 1) ?: 1),
            Triple("hp", tr("当前 HP", "現在 HP", "Current HP"), c?.optInt("hp", 100) ?: 100),
            Triple("hpMax", tr("最大 HP", "最大 HP", "Max HP"), c?.optInt("hpMax", 100) ?: 100),
            Triple("atk", tr("攻击力 ATK", "攻撃力 ATK", "ATK"), c?.optInt("atk", 10) ?: 10),
            Triple("mag", tr("魔法力 MAG", "魔法力 MAG", "MAG"), c?.optInt("mag", 10) ?: 10),
            Triple("def", tr("防御力 DEF", "防御力 DEF", "DEF"), c?.optInt("def", 10) ?: 10),
            Triple("spd", tr("速度 SPD", "素早さ SPD", "SPD"), c?.optInt("spd", 10) ?: 10),
            Triple("skillP", tr("技能点 SkillP", "スキルポイント", "SkillP"), c?.optInt("skillP", 0) ?: 0),
            Triple("bp", tr("斗志 BP 上限5", "BP 上限5", "BP max 5"), c?.optInt("bp", 0) ?: 0),
            Triple("exp", tr("经验值 EXP", "経験値 EXP", "EXP"), c?.optInt("exp", 0) ?: 0)
        )
        val neutralLabel = if (!isBatch) tr("一键强化并回满", "全回復・強化", "Full Heal & Boost") else null
        showDohnaFormDialog(
            title = title,
            summary = if (isBatch) {
                tr("留空的项保持原值不变", "空欄の項目は変更しません", "Leave blank to keep current value")
            } else {
                val sp = c?.optInt("skillP", 0) ?: 0
                val bp = c?.optInt("bp", 0) ?: 0
                tr("当前 SkillP:$sp · BP:$bp", "現在 SkillP:$sp · BP:$bp", "Current SkillP:$sp · BP:$bp")
            },
            fields = fields,
            prefillValues = !isBatch,
            neutralActionLabel = neutralLabel,
            onNeutralAction = if (!isBatch) {
                {
                    confirmHighRiskAction("$title · $neutralLabel") {
                        val boost = JSONObject()
                            .put("target", target)
                            .put("hp", 9999)
                            .put("hpMax", 9999)
                            .put("atk", 999)
                            .put("mag", 999)
                            .put("def", 999)
                            .put("spd", 999)
                            .put("skillP", 999)
                            .put("bp", 6)
                        sendDohnaInGameAction(
                            JSONObject().put("evCharEdit", boost),
                            tr("角色已满状态强化", "キャラを強化しました", "Character boosted")
                        )
                    }
                }
            } else null
        ) { vals ->
            if (vals.isEmpty()) return@showDohnaFormDialog
            val ce = JSONObject().put("target", target)
            for ((k, v) in vals) ce.put(k, v)
            val apply: () -> Unit = {
                sendDohnaInGameAction(
                    JSONObject().put("evCharEdit", ce),
                    tr("角色属性修改已生效", "ステータスを更新しました", "Character updated")
                )
            }
            if (isBatch) {
                confirmHighRiskAction(title, onConfirm = apply)
            } else {
                apply()
            }
        }
    }

    private fun showDohnaBattleQuickDialog() {
        val items = arrayOf(
            tr("敌方全员HP设为1", "敵全員のHPを1にする", "Set All Enemies HP to 1"),
            tr("敌方清除增益并清空MP与怒气", "敵の強化解除＋MP・VPを0化", "Strip Enemy Buffs & Drain MP/VP"),
            tr("我方全员满HP满MP满怒气并净化异常", "味方全員全回復＋弱体解除", "Full Heal & Cleanse All Allies"),
            tr("我方全员满状态并附加攻技速暴击强化", "味方全員全回復＋全能力バフ付与", "Full Heal & Super Buff All Allies")
        )
        dialogBuilder()
            .setTitle(tr("战斗指令", "戦闘クイック", "Battle Actions"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(
                        JSONObject().put("ddBattle1HpEnemies", true),
                        tr("敌方全员HP已设为1", "敵全員のHPを1にしました", "Enemies HP set to 1"),
                        requireBattle = true
                    )
                    1 -> sendDohnaInGameAction(
                        JSONObject().put("ddBattleWeakenEnemies", true),
                        tr("已清除敌方增益并清空MP与怒气", "敵の強化解除・MP/VPゼロ化完了", "Enemy buffs & MP/VP cleared"),
                        requireBattle = true
                    )
                    2 -> sendDohnaInGameAction(
                        JSONObject().put("ddBattleHealAllies", true),
                        tr("我方全员已回满状态并净化异常", "味方全員を全回復しました", "Allies healed & cleansed"),
                        requireBattle = true
                    )
                    3 -> sendDohnaInGameAction(
                        JSONObject().put("ddBattleBoostAllies", true),
                        tr("我方全员已满状态并附加战技强化", "味方全員を全回復・強化しました", "Allies healed & boosted"),
                        requireBattle = true
                    )
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showDohnaCommonCheatsDialog() {
        val items = arrayOf(
            tr("资金增加 100 万", "資金 +1,000,000", "Add 1,000,000 Money"),
            tr("资金增加 1000 万", "資金 +10,000,000", "Add 10,000,000 Money"),
            tr("资金拉满 9.99 亿并回满调教点", "資金カンスト＋調教P全回復", "Max Money & Refill TP"),
            tr("扩建店面单间上限至 10 间并扩充调教点上限", "部屋枠10拡張＋調教P上限10", "Expand Rooms to 10 & TP Max 10"),
            tr("当前已持有消耗品与徽章数量补满 99", "所持済みアイテム・バッジを99個化", "Refill Held Items & Badges to 99"),
            tr("解锁全消耗品与全 31 种正式徽章各 99 个", "全消費アイテム・全31種バッジ×99解放", "Unlock All Consumables & 31 Badges x99"),
            tr("在籍战斗成员全员 HP·MP·怒气回满", "戦闘メンバー全員HP・MP・VP全回復", "Full Heal All Party Members"),
            tr("已入队战斗成员一键满级 Lv99", "加入済みメンバー全員Lv99", "Level 99 All Joined Members"),
            tr("已入队成员全能力永久强化并满好感度", "加入済みメンバー全能力強化＋好感度最大", "Super Boost Joined Members & Max Feel"),
            tr("全员装备专属六阶毕业武器", "全員にランク6最強武器を装備", "Equip Rank 6 Weapons for All Members"),
            tr("全体春销人材精神避孕药回满并治愈崩溃怀孕", "全人材メンタル・ピル回復＋異常治療", "Heal All Workers Mental, Pill & Status"),
            tr("全体春销人材一键 SS 评级·UR 稀有度·四维拉满", "全人材ランクSS・UR・全ステータス最大", "Max All Workers Rank SS, UR & Stats")
        )
        dialogBuilder()
            .setTitle(tr("常用作弊", "定番チート", "Common Cheats"))
            .setItems(items) { _, which ->
                when (which) {
                    0 -> sendDohnaInGameAction(
                        JSONObject().put("ddCheatAddMoney", 1000000),
                        tr("已增加 100 万资金", "資金 +100万を適用しました", "Added 1,000,000 Money")
                    )
                    1 -> sendDohnaInGameAction(
                        JSONObject().put("ddCheatAddMoney", 10000000),
                        tr("已增加 1000 万资金", "資金 +1000万を適用しました", "Added 10,000,000 Money")
                    )
                    2 -> confirmHighRiskAction(items[2]) {
                        sendDohnaInGameAction(
                            JSONObject().put("ddCheatMaxMoney", true),
                            tr("资金已拉满并回满调教点", "資金最大・調教P全回復を適用", "Max Money & TP applied")
                        )
                    }
                    3 -> confirmHighRiskAction(items[3]) {
                        sendDohnaInGameAction(
                            JSONObject().put("ddCheatExpandMansion", true),
                            tr("单间上限已扩至 10 间且调教点上限扩至 10", "部屋枠10・調教P上限10を適用", "Expanded rooms & TP max to 10")
                        )
                    }
                    4 -> confirmHighRiskAction(items[4]) {
                        sendDohnaInGameAction(
                            JSONObject().put("ddCheatHeldItems99", true),
                            tr("已持有消耗品与徽章已补满 99 个", "所持アイテム・バッジを99個にしました", "Held items & badges set to 99")
                        )
                    }
                    5 -> confirmHighRiskAction(items[5]) {
                        sendDohnaInGameAction(
                            JSONObject().put("ddCheatAllItemsBadges99", true),
                            tr("已解锁全部消耗品与 31 种正式徽章各 99 个", "全消費アイテム・バッジ99個を解放", "Unlocked all consumables & badges x99")
                        )
                    }
                    6 -> sendDohnaInGameAction(
                        JSONObject().put("ddCheatPartyFullHeal", true),
                        tr("战斗成员全员状态已回满", "全員全回復しました", "Party fully healed")
                    )
                    7 -> confirmHighRiskAction(items[7]) {
                        sendDohnaInGameAction(
                            JSONObject().put("ddCheatPartyLv99", true),
                            tr("已入队成员已升至 Lv99", "加入済み全員Lv99を適用", "Joined members set to Lv99")
                        )
                    }
                    8 -> confirmHighRiskAction(items[8]) {
                        sendDohnaInGameAction(
                            JSONObject().put("ddCheatPartySuperBoost", true),
                            tr("已入队成员全能力与好感度已强化", "加入済み全員の能力・好感度を強化", "Joined members super boosted")
                        )
                    }
                    9 -> confirmHighRiskAction(items[9]) {
                        sendDohnaInGameAction(
                            JSONObject().put("ddCheatPartyRank6Weapons", true),
                            tr("已为全员装备六阶毕业武器", "全員にランク6武器を装備しました", "Equipped Rank 6 weapons")
                        )
                    }
                    10 -> sendDohnaInGameAction(
                        JSONObject().put("ddCheatWorkersHeal", true),
                        tr("全体人材精神避孕药已回满并治愈异常状态", "全人材の状態を回復しました", "All workers healed")
                    )
                    11 -> confirmHighRiskAction(items[11]) {
                        sendDohnaInGameAction(
                            JSONObject().put("ddCheatWorkersMaxStats", true),
                            tr("全体人材已设为 SS 评级·UR 稀有度·四维拉满", "全人材ステータス最大を適用", "All workers maxed")
                        )
                    }
                }
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showDohnaEditEconomyDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(
                activity,
                tr("请先进入游戏存档", "ロード後に編集してください", "Load a game first"),
                Toast.LENGTH_SHORT
            ).show()
            return
        }
        val phaseStr = dohnaPhaseName(j.optInt("phase", 0))
        val wCnt = j.optInt("workerCount", 0)
        val wLim = j.optInt("workerLimit", 5)
        val gCnt = j.optInt("garageCount", 0)
        val itemKinds = j.optInt("heldItemKinds", 0)
        val badgeKinds = j.optInt("heldBadgeKinds", 0)

        val summary = tr(
            "$phaseStr · 店面：$wCnt/$wLim · 库房：$gCnt · 物品：$itemKinds · 徽章：$badgeKinds",
            "$phaseStr · 店舗：$wCnt/$wLim · 保管：$gCnt · アイテム：$itemKinds · バッジ：$badgeKinds",
            "$phaseStr · Shop: $wCnt/$wLim · Garage: $gCnt · Items: $itemKinds · Badges: $badgeKinds"
        )
        val fields = listOf(
            Triple("ddMoney", tr("持有资金 0~999999999", "所持資金", "Money"), j.optInt("money", 0)),
            Triple("ddTurn", tr("当前天数 1~99999", "現在日数", "Current Day"), j.optInt("turn", 1)),
            Triple("ddTp", tr("当前调教点 TP", "現在調教P", "Current TP"), j.optInt("tp", 0)),
            Triple("ddTpMax", tr("调教点上限 1~99", "調教P上限", "Max TP"), j.optInt("tpMax", 3)),
            Triple("ddWorkerLimit", tr("店面单间上限 1~10", "部屋枠上限 1~10", "Room Limit 1~10"), wLim)
        )
        showDohnaFormDialog(
            title = tr("经营与资源", "経営・資金・日数", "Economy & Resources"),
            summary = summary,
            fields = fields,
            prefillValues = true,
            onApply = { values ->
                val act = JSONObject()
                for ((k, v) in values) act.put(k, v)
                sendDohnaInGameAction(act, tr("修改已生效", "適用しました", "Applied"))
            }
        )
    }

    private fun showDohnaSelectPlayerDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(
                activity,
                tr("请先进入游戏存档", "ロード後に編集してください", "Load a game first"),
                Toast.LENGTH_SHORT
            ).show()
            return
        }
        val arr = j.optJSONArray("ddPlayers")
        if (arr == null || arr.length() == 0) {
            Toast.makeText(activity, tr("暂无战斗成员数据", "メンバーデータなし", "No party members"), Toast.LENGTH_SHORT).show()
            return
        }

        val options = mutableListOf<Triple<Int, JSONObject?, String>>()
        options.add(Triple(-1, null, tr("批量：全部已入队成员", "一括：加入済み全員", "Batch: Joined Members")))
        options.add(Triple(-2, null, tr("批量：全体可操作角色", "一括：全キャラ", "Batch: All Characters")))

        for (i in 0 until arr.length()) {
            val p = arr.optJSONObject(i) ?: continue
            val realIdx = p.optInt("index", i)
            val name = p.optString("name", "").ifBlank { p.optString("id", "#$realIdx") }
            val joined = p.optBoolean("joined", false)
            val lv = p.optInt("level", 1)
            val hp = p.optInt("hp", 0)
            val hpMax = p.optInt("hpMax", 0)
            val joinTag = if (joined) tr("已入队", "加入済", "Joined") else tr("未入队", "未加入", "Not Joined")
            options.add(Triple(realIdx, p, "$name · $joinTag · Lv$lv · HP $hp/$hpMax"))
        }

        val labels = options.map { it.third }.toTypedArray()
        dialogBuilder()
            .setTitle(tr("战斗成员", "戦闘メンバー", "Party Members"))
            .setItems(labels) { _, which ->
                val chosen = options.getOrNull(which) ?: return@setItems
                showDohnaEditPlayerDialog(chosen.first, chosen.second, chosen.third)
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showDohnaEditPlayerDialog(target: Int, p: JSONObject?, labelTitle: String) {
        val single = p != null
        val summary = if (p != null) {
            val wp = p.optString("weaponId", "").ifBlank { tr("无", "なし", "None") }
            val pow = p.optInt("pow", 0)
            val tec = p.optInt("tec", 0)
            val spd = p.optInt("spd", 0)
            val exp = p.optInt("exp", 0)
            tr(
                "武器：$wp · 力量:$pow · 技巧:$tec · 速度:$spd · 经验:$exp",
                "武器：$wp · POW:$pow · TEC:$tec · SPD:$spd · EXP:$exp",
                "Weapon: $wp · POW:$pow · TEC:$tec · SPD:$spd · EXP:$exp"
            )
        } else {
            tr(
                "留空项保持原值",
                "空欄の項目は元の値を維持します",
                "Blank fields keep current values"
            )
        }

        val fields = listOf(
            Triple("level", tr("等级 1~99", "レベル 1~99", "Level 1~99"), p?.optInt("level", 1) ?: 99),
            Triple("addExp", tr("追加升级经验 留空不加", "追加経験値 空欄で加算なし", "Add EXP"), -1),
            Triple("hp", tr("当前HP", "現在HP", "Current HP"), p?.optInt("hp", 0) ?: 9999),
            Triple("mp", tr("当前MP", "現在MP", "Current MP"), p?.optInt("mp", 100) ?: 100),
            Triple("vp", tr("当前怒气VP", "現在VP", "Current VP"), p?.optInt("vp", 0) ?: 100),
            Triple("alterPow", tr("力量永久加成 POW", "POW永久加算", "Bonus POW"), p?.optInt("alterPow", 0) ?: 9999),
            Triple("alterTec", tr("技巧永久加成 TEC", "TEC永久加算", "Bonus TEC"), p?.optInt("alterTec", 0) ?: 9999),
            Triple("alterSpd", tr("速度永久加成 SPD", "SPD永久加算", "Bonus SPD"), p?.optInt("alterSpd", 0) ?: 3000),
            Triple("alterHp", tr("最大HP永久加成", "最大HP永久加算", "Bonus Max HP"), p?.optInt("alterHp", 0) ?: 20000),
            Triple("alterMp", tr("最大MP永久加成", "最大MP永久加算", "Bonus Max MP"), p?.optInt("alterMp", 0) ?: 100),
            Triple("alterVp", tr("最大怒气永久加成", "最大VP永久加算", "Bonus Max VP"), p?.optInt("alterVp", 0) ?: 100),
            Triple("feel", tr("感情好感度 0~99999", "好感度 0~99999", "Affection Feel"), p?.optInt("feel", 0) ?: 9999)
        )

        val neutralLabel = tr("一键强化此目标", "この対象を最大強化", "Max Target")
        showDohnaFormDialog(
            title = labelTitle,
            summary = summary,
            fields = fields,
            prefillValues = single,
            blankByDefaultKeys = setOf("addExp"),
            neutralActionLabel = neutralLabel,
            onNeutralAction = {
                confirmHighRiskAction("$labelTitle · $neutralLabel") {
                    val pe = JSONObject().apply {
                        put("target", target)
                        put("level", 99)
                        put("alterPow", 9999)
                        put("alterTec", 9999)
                        put("alterSpd", 3000)
                        put("alterHp", 20000)
                        put("alterMp", 100)
                        put("alterVp", 100)
                        put("hp", 999999)
                        put("mp", 9999)
                        put("vp", 9999)
                        put("feel", 9999)
                    }
                    sendDohnaInGameAction(
                        JSONObject().put("ddPlayerEdit", pe),
                        tr("战斗成员一键强化已生效", "最大強化を適用しました", "Member maxed")
                    )
                }
            },
            onApply = { values ->
                if (values.isEmpty()) {
                    Toast.makeText(activity, tr("未输入需要修改的数值", "変更する数値が入力されていません", "No values entered"), Toast.LENGTH_SHORT).show()
                    return@showDohnaFormDialog
                }
                val pe = JSONObject().put("target", target)
                val recalcMax = p != null && (
                    values["level"]?.let { it != p.optInt("level", 1) } == true ||
                    values["addExp"]?.let { it > 0 } == true ||
                    values["alterHp"]?.let { it != p.optInt("alterHp", 0) } == true ||
                    values["alterMp"]?.let { it != p.optInt("alterMp", 0) } == true ||
                    values["alterVp"]?.let { it != p.optInt("alterVp", 0) } == true
                )
                for ((k, v) in values) {
                    if (k == "addExp" && v <= 0) continue
                    if (recalcMax && p != null && (k == "hp" || k == "mp" || k == "vp") && v == p.optInt(k, Int.MIN_VALUE)) {
                        continue
                    }
                    pe.put(k, v)
                }
                if (pe.length() <= 1) {
                    Toast.makeText(activity, tr("未输入需要修改的数值", "変更する数値が入力されていません", "No values entered"), Toast.LENGTH_SHORT).show()
                    return@showDohnaFormDialog
                }
                val apply: () -> Unit = {
                    sendDohnaInGameAction(
                        JSONObject().put("ddPlayerEdit", pe),
                        tr("战斗成员数值修改已生效", "適用しました", "Applied")
                    )
                }
                if (target < 0) {
                    confirmHighRiskAction(labelTitle, onConfirm = apply)
                } else {
                    apply()
                }
            }
        )
    }

    private fun showDohnaSelectWorkerDialog() {
        val j = readLiveJson()
        if (!j.optBoolean("inGame", false)) {
            Toast.makeText(
                activity,
                tr("请先进入游戏存档", "ロード後に編集してください", "Load a game first"),
                Toast.LENGTH_SHORT
            ).show()
            return
        }
        val arr = j.optJSONArray("ddWorkers")
        val totalCnt = j.optInt("workerCount", 0) + j.optInt("garageCount", 0)
        if (totalCnt <= 0 || arr == null || arr.length() == 0) {
            Toast.makeText(
                activity,
                tr("暂无春销人材", "ハルウリ人材なし", "No brothel workers"),
                Toast.LENGTH_SHORT
            ).show()
            return
        }

        data class WorkerTarget(val scope: Int, val index: Int, val obj: JSONObject?, val label: String)
        val options = mutableListOf(
            WorkerTarget(0, -1, null, tr("批量：店面全体人材", "一括：店舗の全人材", "Batch: Shop Workers")),
            WorkerTarget(1, -1, null, tr("批量：库房全体人材", "一括：保管庫の全人材", "Batch: Garage Workers")),
            WorkerTarget(2, -1, null, tr("批量：全体在籍人材", "一括：全在籍人材", "Batch: All Workers"))
        )

        for (i in 0 until arr.length()) {
            val w = arr.optJSONObject(i) ?: continue
            val sc = w.optInt("scope", 0)
            val idx = w.optInt("index", 0)
            val locTag = if (sc == 0) tr("店面", "店舗", "Shop") else tr("库房", "保管", "Garage")
            val name = w.optString("name", "").ifBlank { "#$idx" }
            val rk = dohnaWorkerRankName(w.optInt("rank", 0))
            val rr = dohnaWorkerRarityName(w.optInt("rarity", 0))
            val lks = w.optInt("looks", 0)
            val tec = w.optInt("technic", 0)
            val men = w.optInt("mental", 0)
            options.add(WorkerTarget(sc, idx, w, "$locTag · $name · 评级$rk · $rr · 貌$lks 技$tec 心$men"))
        }

        val labels = options.map { it.label }.toTypedArray()
        dialogBuilder()
            .setTitle(tr("春销人材", "ハルウリ人材", "Brothel Workers"))
            .setItems(labels) { _, which ->
                val chosen = options.getOrNull(which) ?: return@setItems
                showDohnaEditWorkerDialog(chosen.scope, chosen.index, chosen.obj, chosen.label)
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    private fun showDohnaEditWorkerDialog(scope: Int, index: Int, w: JSONObject?, labelTitle: String) {
        val single = w != null
        val summary = tr(
            "评级 0~9：D~SS · 稀有度 0~5：N~UR · 状态 0/1${if (!single) " · 留空保持原值" else ""}",
            "ランク 0~9：D〜SS · レア度 0~5：N〜UR · 状態 0/1",
            "Rank 0~9: D..SS · Rarity 0~5: N..UR · State 0/1"
        )
        val fields = listOf(
            Triple("rank", tr("综合评级 0~9", "総合ランク 0~9", "Rank 0~9"), w?.optInt("rank", 0) ?: 9),
            Triple("rarity", tr("稀有度 0~5", "レア度 0~5", "Rarity 0~5"), w?.optInt("rarity", 0) ?: 5),
            Triple("looks", tr("容貌 LKS 0~9999", "ルックス 0~9999", "Looks 0~9999"), w?.optInt("looks", 0) ?: 9999),
            Triple("technic", tr("技巧 TEC 0~9999", "テクニック 0~9999", "Technic 0~9999"), w?.optInt("technic", 0) ?: 9999),
            Triple("mental", tr("精神 MEN 0~9999", "メンタル 0~9999", "Mental 0~9999"), w?.optInt("mental", 0) ?: 9999),
            Triple("pill", tr("避孕药 DEF 0~255", "ピル効果 0~255", "Pill DEF 0~255"), w?.optInt("pill", 0) ?: 255),
            Triple("virgin", tr("处女状态 0或1", "処女状態 0/1", "Virgin 0/1"), if (w?.optBoolean("virgin", false) == true) 1 else 0),
            Triple("pregnance", tr("怀孕状态 0或1", "妊娠状態 0/1", "Pregnant 0/1"), if (w?.optBoolean("pregnance", false) == true) 1 else 0),
            Triple("insane", tr("精神崩溃 0或1", "精神崩壊 0/1", "Insane 0/1"), if (w?.optBoolean("insane", false) == true) 1 else 0)
        )

        val neutralLabel = tr("一键拉满此目标", "この対象を最大化", "Max Target")
        showDohnaFormDialog(
            title = labelTitle,
            summary = summary,
            fields = fields,
            prefillValues = single,
            neutralActionLabel = neutralLabel,
            onNeutralAction = {
                confirmHighRiskAction("$labelTitle · $neutralLabel") {
                    val we = JSONObject().apply {
                        put("scope", scope)
                        put("index", index)
                        put("rank", 9)
                        put("rarity", 5)
                        put("looks", 9999)
                        put("technic", 9999)
                        put("mental", 9999)
                        put("pill", 255)
                        put("pregnance", 0)
                        put("insane", 0)
                    }
                    sendDohnaInGameAction(
                        JSONObject().put("ddWorkerEdit", we),
                        tr("春销人材一键拉满已生效", "人材最大化を適用しました", "Worker maxed")
                    )
                }
            },
            onApply = { values ->
                if (values.isEmpty()) {
                    Toast.makeText(activity, tr("未输入需要修改的数值", "変更する数値が入力されていません", "No values entered"), Toast.LENGTH_SHORT).show()
                    return@showDohnaFormDialog
                }
                val we = JSONObject()
                    .put("scope", scope)
                    .put("index", index)
                for ((k, v) in values) we.put(k, v)
                val apply: () -> Unit = {
                    sendDohnaInGameAction(
                        JSONObject().put("ddWorkerEdit", we),
                        tr("春销人材数值修改已生效", "適用しました", "Applied")
                    )
                }
                if (index < 0) {
                    confirmHighRiskAction(labelTitle, onConfirm = apply)
                } else {
                    apply()
                }
            }
        )
    }

    private fun showDohnaFormDialog(
        title: String,
        summary: String?,
        fields: List<Triple<String, String, Int>>,
        prefillValues: Boolean,
        blankByDefaultKeys: Set<String> = emptySet(),
        neutralActionLabel: String? = null,
        onNeutralAction: (() -> Unit)? = null,
        onApply: (Map<String, Int>) -> Unit
    ) {
        val uiCtx = AppSettings.wrapDialogContext(activity)
        val scroll = ScrollView(uiCtx)
        val container = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
            setPaddingRelative(dp(24), dp(8), dp(20), dp(4))
        }
        if (!summary.isNullOrBlank()) {
            val tip = TextView(uiCtx).apply {
                text = summary
                setTextAppearance(R.style.TextAppearance_Launcher_Caption)
                textSize = 13f
                setTextColor(uiCtx.getColor(R.color.ui_text_secondary))
                setPadding(0, 0, 0, dp(8))
            }
            container.addView(tip)
        }
        val inputs = LinkedHashMap<String, EditText>()
        for ((key, label, defVal) in fields) {
            val row = LinearLayout(uiCtx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                minimumHeight = dp(48)
                setPadding(0, dp(2), 0, dp(2))
            }
            val tv = TextView(uiCtx).apply {
                text = label
                setTextAppearance(R.style.TextAppearance_Launcher_Body)
                setTextColor(uiCtx.getColor(R.color.ui_text_primary))
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.25f)
            }
            val shouldPrefill = prefillValues && !blankByDefaultKeys.contains(key)
            val et = EditText(uiCtx).apply {
                inputType = InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_SIGNED
                if (shouldPrefill) {
                    setText(defVal.toString())
                } else {
                    hint = tr("留空保持不变", "空欄で変更なし", "Blank = keep")
                }
                setSingleLine(true)
                textSize = 15f
                setTextColor(uiCtx.getColor(R.color.ui_text_primary))
                setHintTextColor(uiCtx.getColor(R.color.ui_text_tertiary))
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 0.75f).apply {
                    marginStart = dp(12)
                }
            }
            inputs[key] = et
            row.addView(tv)
            row.addView(et)
            container.addView(row)
        }
        scroll.addView(container)

        val builder = dialogBuilder()
            .setTitle(title)
            .setView(scroll)
            .setPositiveButton(R.string.ok, null)
            .setNegativeButton(R.string.cancel, null)
        if (!neutralActionLabel.isNullOrBlank() && onNeutralAction != null) {
            builder.setNeutralButton(neutralActionLabel, null)
        }
        val dlg = builder.show()
        dlg.getButton(AlertDialog.BUTTON_POSITIVE)?.setOnClickListener {
            val out = LinkedHashMap<String, Int>()
            for ((key, et) in inputs) {
                val v = et.text.toString().trim().toIntOrNull()
                if (v != null) out[key] = v
            }
            pendingDismissOnConfirm = dlg
            highRiskConfirmOpened = false
            onApply(out)
            if (!highRiskConfirmOpened) {
                pendingDismissOnConfirm = null
                dlg.dismiss()
            }
        }
        if (!neutralActionLabel.isNullOrBlank() && onNeutralAction != null) {
            dlg.getButton(AlertDialog.BUTTON_NEUTRAL)?.setOnClickListener {
                pendingDismissOnConfirm = dlg
                highRiskConfirmOpened = false
                onNeutralAction.invoke()
                if (!highRiskConfirmOpened) {
                    pendingDismissOnConfirm = null
                    dlg.dismiss()
                }
            }
        }
    }

    private fun showNumberInputDialog(
        title: String,
        fields: List<Triple<String, String, Int>>,
        confirmHighRisk: Boolean = false
    ) {
        val uiCtx = AppSettings.wrapDialogContext(activity)
        val scroll = ScrollView(uiCtx)
        val container = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
            setPaddingRelative(dp(24), dp(8), dp(20), dp(4))
        }
        val inputs = LinkedHashMap<String, EditText>()
        for ((key, label, defVal) in fields) {
            val row = LinearLayout(uiCtx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                minimumHeight = dp(48)
                setPadding(0, dp(2), 0, dp(2))
            }
            val tv = TextView(uiCtx).apply {
                text = label
                setTextAppearance(R.style.TextAppearance_Launcher_Body)
                setTextColor(uiCtx.getColor(R.color.ui_text_primary))
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.2f)
            }
            val et = EditText(uiCtx).apply {
                inputType = InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_SIGNED
                setText(defVal.toString())
                setSingleLine(true)
                textSize = 15f
                setTextColor(uiCtx.getColor(R.color.ui_text_primary))
                setHintTextColor(uiCtx.getColor(R.color.ui_text_tertiary))
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 0.8f).apply {
                    marginStart = dp(12)
                }
            }
            inputs[key] = et
            row.addView(tv)
            row.addView(et)
            container.addView(row)
        }
        scroll.addView(container)

        val dlg = dialogBuilder()
            .setTitle(title)
            .setView(scroll)
            .setPositiveButton(R.string.ok, null)
            .setNegativeButton(R.string.cancel, null)
            .show()
        dlg.getButton(AlertDialog.BUTTON_POSITIVE)?.setOnClickListener {
            val act = JSONObject()
            for ((key, et) in inputs) {
                val v = et.text.toString().trim().toIntOrNull()
                if (v != null) act.put(key, v)
            }
            if (act.length() == 0) {
                dlg.dismiss()
                return@setOnClickListener
            }
            val apply = {
                sendAction(act, tr("修改已生效", "適用しました", "Applied"))
            }
            if (confirmHighRisk) {
                pendingDismissOnConfirm = dlg
                highRiskConfirmOpened = false
                confirmHighRiskAction(title, onConfirm = apply)
            } else {
                dlg.dismiss()
                apply()
            }
        }
    }

    @JvmName("showUpscalingDialogForTest")
    internal fun showUpscalingDialog(
        gameDir: File,
        isLegacySystem3: Boolean,
        xsAct: XSystem4Activity?
    ) {
        val currentCfg = GameUpscaling.getConfig(activity, gameDir)
        val modes = GameUpscaling.values()
        val labels = modes.map { activity.getString(it.labelRes) }.toTypedArray()
        val checkedIndex = modes.indexOf(currentCfg.mode).coerceAtLeast(0)
        val liveApply = xsAct?.supportsLiveUpscaling() ?: true

        dialogBuilder()
            .setTitle(tr("画面超分", "アップスケーリング", "Image Upscaling"))
            .setSingleChoiceItems(labels, checkedIndex) { dlg, which ->
                val mode = modes.getOrNull(which) ?: return@setSingleChoiceItems
                val newCfg = if (mode == currentCfg.mode) currentCfg else GameUpscalingConfig.forMode(mode)
                GameUpscaling.setConfig(activity, gameDir, newCfg)
                if (liveApply) {
                    xsAct?.applyAndReloadUpscaling(newCfg)
                    Toast.makeText(
                        activity,
                        tr("画面超分已实时生效", "超解像設定をリアルタイム適用しました", "Upscaling applied live"),
                        Toast.LENGTH_SHORT
                    ).show()
                } else {
                    Toast.makeText(
                        activity,
                        tr("画面超分已保存，重启游戏后生效", "超解像設定を保存しました（再起動後に反映）", "Upscaling saved; restart game to apply"),
                        Toast.LENGTH_SHORT
                    ).show()
                }
                dlg.dismiss()
            }
            .setNeutralButton(tr("高级微调…", "詳細調整…", "Fine-Tune…")) { _, _ ->
                val gid = xsAct?.currentGamepadGameId()
                val displayTitle = gid?.let { GameCatalog.descriptorFor(activity, it).title } ?: gameDir.name
                val intent = Intent(activity, GameUpscalingActivity::class.java)
                    .putExtra(GameUpscalingActivity.EXTRA_GAME_PATH, gameDir.path)
                    .putExtra(GameUpscalingActivity.EXTRA_GAME_ID, gid)
                    .putExtra(GameUpscalingActivity.EXTRA_GAME_TITLE, displayTitle)
                activity.startActivity(intent)
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
    }

    @Volatile
    internal var liveUiScalePreviewHookForTest: ((Int, Int) -> Unit)? = null

    @Volatile
    internal var redrawHookForTest: (() -> Unit)? = null

    private fun currentGameFontPath(): String? =
        (activity as? XSystem4Activity)?.currentGameFontPath()

    private fun requestImmediateNativeRedraw() {
        redrawHookForTest?.invoke()
        (activity as? XSystem4Activity)?.requestNativeRedrawSafely()
    }

    private fun applyLiveUiScalePreview(fontPct: Int, scrollbarPct: Int) {
        val clampedFont = GameModifierBridge.clampFontScale(fontPct)
        val clampedScrollbar = GameModifierBridge.clampScrollbarScale(scrollbarPct)
        liveUiScalePreviewHookForTest?.invoke(clampedFont, clampedScrollbar)
        if (GameModifierBridge.isLoaded()) {
            try {
                GameModifierBridge.nativeSetUiScale(clampedFont, clampedScrollbar)
            } catch (_: Throwable) {
            }
        }
        requestImmediateNativeRedraw()
    }

    @JvmName("showFontScaleDialog")
    internal fun showFontScaleDialog() {
        val gameKey = currentUiScaleGameKey() ?: return
        val fontPath = currentGameFontPath()
        val fontId = (activity as? XSystem4Activity)?.currentGameFontIdOrNull()
            ?: FontAdjustments.fontIdForPath(activity, fontPath)
        val currentScrollbarPct = GameModifierBridge.getScrollbarScalePercent(activity, gameKey)
        showScaleSliderDialog(
            title = tr("字体大小", "文字サイズ", "Font Size"),
            description = tr(
                "仅对当前游戏生效 · 范围 75%~160%，默认 100%",
                "このゲームのみ適用 · 範囲 75%~160% · 標準 100%",
                "Current game only · Range 75%~160% · Default 100%"
            ),
            minPct = GameModifierBridge.MIN_FONT_SCALE_PCT,
            maxPct = GameModifierBridge.MAX_FONT_SCALE_PCT,
            defaultPct = GameModifierBridge.DEFAULT_FONT_SCALE_PCT,
            stepPct = 5,
            currentPct = FontAdjustments.effectiveFontSizePercentForFontId(activity, gameKey, fontId),
            presets = listOf(80, 90, 100, 115, 130, 150),
            applyPct = { pct ->
                FontAdjustments.setFontSizePercentForFontId(activity, gameKey, fontId, pct)
                GameModifierBridge.syncUiScaleToNativeWithFontId(activity, gameKey, fontPath, fontId)
                requestImmediateNativeRedraw()
            },
            previewPct = { pct ->
                applyLiveUiScalePreview(fontPct = pct, scrollbarPct = currentScrollbarPct)
            },
            onConfirmedToast = { pct, isReset ->
                val msg = if (isReset) {
                    tr("已恢复默认 100%", "100% に戻しました", "Reset to 100%")
                } else {
                    tr("已设为 $pct%", "$pct% に設定しました", "Set to $pct%")
                }
                Toast.makeText(activity, msg, Toast.LENGTH_SHORT).show()
            }
        )
    }

    @JvmName("showScrollbarScaleDialog")
    internal fun showScrollbarScaleDialog() {
        val gameKey = currentUiScaleGameKey() ?: return
        val fontPath = currentGameFontPath()
        val fontId = (activity as? XSystem4Activity)?.currentGameFontIdOrNull()
            ?: FontAdjustments.fontIdForPath(activity, fontPath)
        val currentFontPct = FontAdjustments.effectiveFontSizePercentForFontId(activity, gameKey, fontId)
        showScaleSliderDialog(
            title = tr("滚动条", "スクロールバー", "Scrollbar"),
            description = tr(
                "仅对当前游戏生效 · 范围 100%~300%，默认 100%",
                "このゲームのみ適用 · 範囲 100%~300% · 標準 100%",
                "Current game only · Range 100%~300% · Default 100%"
            ),
            minPct = GameModifierBridge.MIN_SCROLLBAR_SCALE_PCT,
            maxPct = GameModifierBridge.MAX_SCROLLBAR_SCALE_PCT,
            defaultPct = GameModifierBridge.DEFAULT_SCROLLBAR_SCALE_PCT,
            stepPct = 10,
            currentPct = GameModifierBridge.getScrollbarScalePercent(activity, gameKey),
            presets = listOf(100, 130, 160, 200, 250, 300),
            applyPct = { pct ->
                GameModifierBridge.setScrollbarScalePercent(activity, gameKey, pct)
                requestImmediateNativeRedraw()
            },
            previewPct = { pct ->
                applyLiveUiScalePreview(fontPct = currentFontPct, scrollbarPct = pct)
            },
            onConfirmedToast = { pct, isReset ->
                val msg = if (isReset) {
                    tr("已恢复默认 100%", "100% に戻しました", "Reset to 100%")
                } else {
                    tr("已设为 $pct%", "$pct% に設定しました", "Set to $pct%")
                }
                Toast.makeText(activity, msg, Toast.LENGTH_SHORT).show()
            }
        )
    }

    private fun showQuickSaveDialog() {
        val xsAct = activity as? XSystem4Activity
        QuickSaveDialog.show(
            activity = activity,
            accentColor = currentGameAccentColor(),
            dialogBuilder = ::dialogBuilder,
            onLoaded = {
                xsAct?.setCtrlSkipLatched(false)
            }
        )
    }

    private fun showAudioMixerDialog(isSys3x: Boolean) {
        val gameKey = currentUiScaleGameKey()
        val initialCfg = GameModifierBridge.getAudioMixerConfig(activity, gameKey)
        val nativeState = GameModifierBridge.getNativeAudioMixerState()
        val hasVoice = if (nativeState.initialized) nativeState.hasVoice else !isSys3x
        AudioMixerDialog.show(
            activity = activity,
            accentColor = currentGameAccentColor(),
            initialConfig = initialCfg,
            hasVoice = hasVoice,
            isLiveSession = true,
            dialogBuilder = ::dialogBuilder,
            onLivePreview = { preview ->
                GameModifierBridge.applyLiveAudioMixerPreview(preview)
            },
            onSave = { saved, isReset ->
                GameModifierBridge.setAudioMixerConfig(activity, gameKey, saved)
                val msg = if (isReset) {
                    tr("独立混音器已恢复默认", "オーディオミキサーを標準に戻しました", "Audio mixer reset to default")
                } else {
                    tr("独立混音器设置已保存", "オーディオミキサー設定を保存しました", "Audio mixer settings saved")
                }
                Toast.makeText(activity, msg, Toast.LENGTH_SHORT).show()
            }
        )
    }

    @JvmName("showGameSpeedDialog")
    internal fun showGameSpeedDialog() {
        val gameKey = currentUiScaleGameKey()
        showScaleSliderDialog(
            title = tr("游戏倍速", "ゲーム速度", "Game Speed"),
            description = tr(
                "仅对当前游戏生效 · 范围 0.5x~5.0x，默认 1.0x（不影响音频与触控）",
                "このゲームのみ適用 · 範囲 0.5x~5.0x · 標準 1.0x（音声・操作は等速）",
                "Current game only · Range 0.5x~5.0x · Default 1.0x (audio & touch unaffected)"
            ),
            minPct = GameModifierBridge.MIN_GAME_SPEED_PCT,
            maxPct = GameModifierBridge.MAX_GAME_SPEED_PCT,
            defaultPct = GameModifierBridge.DEFAULT_GAME_SPEED_PCT,
            stepPct = 25,
            currentPct = GameModifierBridge.getGameSpeedPercent(activity, gameKey),
            presets = listOf(100, 150, 200, 300, 400, 500),
            applyPct = { pct ->
                GameModifierBridge.setGameSpeedPercent(activity, gameKey, pct)
                refreshSpeedBadge(pct)
            },
            onConfirmedToast = { pct, isReset ->
                val label = GameModifierBridge.formatGameSpeed(pct)
                val msg = if (isReset) {
                    tr("已恢复默认 $label", "$label に戻しました", "Reset to $label")
                } else {
                    tr("游戏倍速已设为 $label", "ゲーム速度を $label に設定しました", "Game speed set to $label")
                }
                Toast.makeText(activity, msg, Toast.LENGTH_SHORT).show()
            },
            sliderQuantum = 5,
            formatValue = { pct -> GameModifierBridge.formatGameSpeed(pct) },
            formatStep = { delta ->
                if (delta >= 0) "+0.25x" else "-0.25x"
            },
            formatHeader = { pct ->
                val label = GameModifierBridge.formatGameSpeed(pct)
                tr("当前倍速：$label", "現在速度：$label", "Speed: $label")
            },
            previewPct = { pct ->
                GameModifierBridge.applyLiveGameSpeedPreview(pct)
                refreshSpeedBadge(pct)
            }
        )
    }

    private fun showScaleSliderDialog(
        title: String,
        description: String,
        minPct: Int,
        maxPct: Int,
        defaultPct: Int,
        stepPct: Int,
        currentPct: Int,
        presets: List<Int>,
        applyPct: (Int) -> Unit,
        previewPct: (Int) -> Unit,
        onConfirmedToast: (Int, Boolean) -> Unit,
        sliderQuantum: Int = 1,
        formatValue: (Int) -> String = { "$it%" },
        formatStep: (Int) -> String = { delta -> if (delta >= 0) "+$delta%" else "$delta%" },
        formatHeader: (Int) -> String = { pct ->
            tr(
                "当前比例：${formatValue(pct)}",
                "現在倍率：${formatValue(pct)}",
                "Current: ${formatValue(pct)}"
            )
        }
    ) {
        val quantum = sliderQuantum.coerceAtLeast(1)
        val initialPct = currentPct.coerceIn(minPct, maxPct)
        var selectedPct = initialPct
        var lastPreviewedPct = initialPct
        var confirmed = false
        var updatingBar = false

        fun applyLivePreview(pct: Int) {
            val clamped = pct.coerceIn(minPct, maxPct)
            if (clamped != lastPreviewedPct) {
                lastPreviewedPct = clamped
                previewPct(clamped)
            }
        }

        val uiCtx = AppSettings.wrapDialogContext(activity)
        val accent = currentGameAccentColor()
        val scroll = ScrollView(uiCtx)
        val container = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(24), dp(4), dp(24), dp(8))
            clipToPadding = false
        }

        val descTv = TextView(uiCtx).apply {
            text = description
            setTextAppearance(R.style.TextAppearance_Launcher_Caption)
            textSize = 13f
            setLineSpacing(dp(2).toFloat(), 1f)
            setPadding(0, 0, 0, dp(14))
        }
        container.addView(descTv)

        val headerRow = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val valueTv = TextView(uiCtx).apply {
            layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
            setTextAppearance(R.style.TextAppearance_Launcher_CardTitle)
        }
        val seekBar = SeekBar(uiCtx).apply {
            max = (maxPct - minPct) / quantum
            progress = (selectedPct - minPct) / quantum
            UiKit.tintSeekBar(this, accent)
            setPadding(dp(8), dp(14), dp(8), dp(14))
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                marginStart = -dp(8)
                marginEnd = -dp(8)
            }
        }

        fun updateSelected(newPct: Int, syncSeek: Boolean, previewNow: Boolean) {
            selectedPct = newPct.coerceIn(minPct, maxPct)
            valueTv.text = formatHeader(selectedPct)
            if (syncSeek) {
                updatingBar = true
                seekBar.progress = (selectedPct - minPct) / quantum
                updatingBar = false
            }
            if (previewNow) {
                applyLivePreview(selectedPct)
            }
        }

        fun stepButton(label: String, delta: Int) =
            Button(uiCtx, null, 0, R.style.Widget_Launcher_Button_Small).apply {
                text = label
                minWidth = dp(60)
                UiKit.styleTonalAccentButton(this, accent)
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply { marginStart = dp(8) }
                setOnClickListener { updateSelected(selectedPct + delta, true, true) }
            }
        val minusBtn = stepButton(formatStep(-stepPct), -stepPct)
        val plusBtn = stepButton(formatStep(stepPct), stepPct)
        headerRow.addView(valueTv)
        headerRow.addView(minusBtn)
        headerRow.addView(plusBtn)
        container.addView(headerRow)
        container.addView(seekBar)

        seekBar.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(bar: SeekBar?, progress: Int, fromUser: Boolean) {
                if (updatingBar) return
                updateSelected(minPct + progress * quantum, syncSeek = false, previewNow = fromUser)
            }
            override fun onStartTrackingTouch(bar: SeekBar?) {}
            override fun onStopTrackingTouch(bar: SeekBar?) {
                applyLivePreview(selectedPct)
            }
        })

        for ((rowIndex, chunk) in presets.chunked(3).withIndex()) {
            val row = LinearLayout(uiCtx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply { topMargin = if (rowIndex > 0) dp(8) else 0 }
            }
            for ((index, preset) in chunk.withIndex()) {
                val btn = Button(uiCtx).apply {
                    text = formatValue(preset)
                    UiKit.styleTonalAccentButton(this, accent)
                    layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                        marginStart = if (index > 0) dp(8) else 0
                    }
                    setOnClickListener { updateSelected(preset, true, true) }
                }
                row.addView(btn)
            }
            container.addView(row)
        }

        updateSelected(selectedPct, true, false)
        scroll.addView(container)

        fun revertPreviewIfUnconfirmed() {
            if (!confirmed && lastPreviewedPct != initialPct) {
                lastPreviewedPct = initialPct
                previewPct(initialPct)
            }
        }

        val defaultLabel = formatValue(defaultPct)
        dialogBuilder()
            .setTitle(title)
            .setView(scroll)
            .setPositiveButton(R.string.ok) { _, _ ->
                confirmed = true
                lastPreviewedPct = selectedPct
                applyPct(selectedPct)
                onConfirmedToast(selectedPct, false)
            }
            .setNeutralButton(tr("恢复默认 $defaultLabel", "標準 $defaultLabel", "Reset $defaultLabel")) { _, _ ->
                confirmed = true
                lastPreviewedPct = defaultPct
                applyPct(defaultPct)
                onConfirmedToast(defaultPct, true)
            }
            .setNegativeButton(R.string.cancel) { _, _ ->
                revertPreviewIfUnconfirmed()
            }
            .setOnCancelListener {
                revertPreviewIfUnconfirmed()
            }
            .setOnDismissListener {
                revertPreviewIfUnconfirmed()
            }
            .show()
    }
}
