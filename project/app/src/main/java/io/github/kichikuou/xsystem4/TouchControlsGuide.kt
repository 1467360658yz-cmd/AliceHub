package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.util.TypedValue
import android.view.ContextThemeWrapper
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.io.File

enum class TouchGuideEngine {
    SYSTEM_35,
    SYSTEM_4,
    LEGACY_SYSTEM_3
}

data class TouchControlMapping(
    val gesture: String,
    val replaces: String,
    val detail: String,
    val emphasized: Boolean = false
)

data class TouchGuideSection(
    val engine: TouchGuideEngine,
    val tabLabel: String,
    val subtitle: String,
    val tipTitle: String,
    val tipBody: String,
    val items: List<TouchControlMapping>
)

object TouchControlsGuide {

    private val LEGACY_SYSTEM3_IDS = setOf(
        GameCatalog.ID_RANCE1CLASSIC,
        GameCatalog.ID_RANCE2CLASSIC,
        GameCatalog.ID_RANCE3CLASSIC,
        GameCatalog.ID_AMBIVALENZ,
        GameCatalog.ID_AYUMI,
        GameCatalog.ID_AYUMIHINT,
        GameCatalog.ID_AYUMILIVE,
        GameCatalog.ID_BUNKASAI,
        GameCatalog.ID_CRESCENT,
        GameCatalog.ID_DPS,
        GameCatalog.ID_DPSALL,
        GameCatalog.ID_DPSSGFAHREN,
        GameCatalog.ID_DPSSGKATEI,
        GameCatalog.ID_DPSSGNOBUNAGA,
        GameCatalog.ID_DPSSG2ANTIQUE,
        GameCatalog.ID_DPSSG2IKENAI,
        GameCatalog.ID_DPSSG2AKAI,
        GameCatalog.ID_DPSSG3RABBIT,
        GameCatalog.ID_DPSSG3SHINKON,
        GameCatalog.ID_DPSSG3SOTSUGYOU,
        GameCatalog.ID_FUKEI,
        GameCatalog.ID_FUNNYBEE,
        GameCatalog.ID_GAKUENKING,
        GameCatalog.ID_INTRUDER,
        GameCatalog.ID_LITTLEVAMPIRE,
        GameCatalog.ID_MUGENHOUYOU,
        GameCatalog.ID_NINGYO,
        GameCatalog.ID_NISENAGURI,
        GameCatalog.ID_ONLYYOU,
        GameCatalog.ID_OTOMESENKI,
        GameCatalog.ID_PROGOMAKE,
        GameCatalog.ID_PROSTUDENTG,
        GameCatalog.ID_SDPSKAIZOKU,
        GameCatalog.ID_SDPSMARIA,
        GameCatalog.ID_SDPSTONO,
        GameCatalog.ID_TENGU,
        GameCatalog.ID_TOUSHIN2SP,
        GameCatalog.ID_YAKATA1,
        GameCatalog.ID_YAKATA2,
        GameCatalog.ID_YAKATA3
    )

    private val SYSTEM35_IDS = setOf(
        GameCatalog.ID_ATLACHNACHA,
        GameCatalog.ID_BALLOONPOP,
        GameCatalog.ID_BUROBURO,
        GameCatalog.ID_CAROL,
        GameCatalog.ID_CIELCLAIRE,
        GameCatalog.ID_DAIAKUJI,
        GameCatalog.ID_DALK,
        GameCatalog.ID_DARCROWS,
        GameCatalog.ID_DEKIRUKANA,
        GameCatalog.ID_DIABOLIQUE,
        GameCatalog.ID_DRSTOP,
        GameCatalog.ID_ESCALAYER,
        GameCatalog.ID_GAKUENHYOURYUU,
        GameCatalog.ID_GAKUENHYOURYUU2,
        GameCatalog.ID_GAKUENKINGEX,
        GameCatalog.ID_HIYOKO2,
        GameCatalog.ID_HUSHABY,
        GameCatalog.ID_IKUSAMIKO,
        GameCatalog.ID_KAERUALICE,
        GameCatalog.ID_KAERUNYO,
        GameCatalog.ID_KATSUMI,
        GameCatalog.ID_KICHIKUOU,
        GameCatalog.ID_KOREDPS,
        GameCatalog.ID_KUDAKERO,
        GameCatalog.ID_MAIDNOSUSUME,
        GameCatalog.ID_MAMATOTO,
        GameCatalog.ID_MAMORIGAMI,
        GameCatalog.ID_MASQUERADE,
        GameCatalog.ID_NIGHTDEMON,
        GameCatalog.ID_NINGENGARI,
        GameCatalog.ID_ONLYYOURECROSS,
        GameCatalog.ID_OTHELLOT,
        GameCatalog.ID_OUDOUYUUSHA,
        GameCatalog.ID_PASTELCHIME,
        GameCatalog.ID_PERSIOM,
        GameCatalog.ID_PROSTUDENTGOOD,
        GameCatalog.ID_RANCE04,
        GameCatalog.ID_RANCE41,
        GameCatalog.ID_RANCE42,
        GameCatalog.ID_RANCE5D,
        GameCatalog.ID_REISHIKI,
        GameCatalog.ID_SEEINAO,
        GameCatalog.ID_SELFGAME,
        GameCatalog.ID_TATAKIKOROSHI,
        GameCatalog.ID_TOBIRA,
        GameCatalog.ID_TOUSHIN1,
        GameCatalog.ID_TOUSHIN2,
        GameCatalog.ID_TSUMAMIGUI,
        GameCatalog.ID_TSUMAMIGUI2,
        GameCatalog.ID_UMINIOCHITE,
        GameCatalog.ID_YAKATA456,
        GameCatalog.ID_YOUSEI
    )

    private fun hasInstalledSystem4Files(dir: File?): Boolean {
        if (dir == null || !dir.isDirectory) return false
        val files = dir.listFiles()?.filter { it.isFile }.orEmpty()
        return files.any { file ->
            val name = file.name
            name.endsWith(".ain", ignoreCase = true) ||
                GameCatalog.isSystem4LaunchIni(name)
        }
    }

    fun resolveEngine(
        gameDir: File? = null,
        gameId: String? = null,
        isSystem3x: Boolean = false,
        isLegacySystem3: Boolean = false
    ): TouchGuideEngine {
        if (isLegacySystem3 || GameCatalog.isLegacySystem3GameDir(gameDir)) {
            return TouchGuideEngine.LEGACY_SYSTEM_3
        }
        if (isSystem3x || GameCatalog.isSystem3xGameDir(gameDir)) {
            return TouchGuideEngine.SYSTEM_35
        }
        if (hasInstalledSystem4Files(gameDir)) {
            return TouchGuideEngine.SYSTEM_4
        }
        val normalizedId = gameId?.trim()?.lowercase().orEmpty()
        if (normalizedId in LEGACY_SYSTEM3_IDS) {
            return TouchGuideEngine.LEGACY_SYSTEM_3
        }
        if (normalizedId in SYSTEM35_IDS) {
            return TouchGuideEngine.SYSTEM_35
        }
        return TouchGuideEngine.SYSTEM_4
    }

    private fun tr(isZh: Boolean, isJa: Boolean, zh: String, ja: String, en: String): String =
        when {
            isZh -> zh
            isJa -> ja
            else -> en
        }

    fun sectionFor(engine: TouchGuideEngine, isZh: Boolean, isJa: Boolean): TouchGuideSection {
        fun t(zh: String, ja: String, en: String) = tr(isZh, isJa, zh, ja, en)
        return when (engine) {
            TouchGuideEngine.SYSTEM_35 -> TouchGuideSection(
                engine = engine,
                tabLabel = "System 3.5",
                subtitle = t(
                    "适用于《鬼畜王兰斯》《兰斯 IV》《斗神都市 II》《超昂天使》等 System 3.5 / 3.9 作品",
                    "『鬼畜王ランス』『ランスIV』『闘神都市II』『超昂天使』などの System 3.5 / 3.9 作品向け",
                    "For System 3.5 / 3.9 titles such as Kichikuou Rance, Rance IV, Toushin Toshi II, and Escalayer"
                ),
                tipTitle = t("右键高频操作技巧", "右クリック多用時のコツ", "Frequent Right-Click Tip"),
                tipBody = t(
                    "《鬼畜王兰斯》等需要频繁右击的作品，除了双指轻点外，还可以单手直接点按画面两侧的黑边触发右键，或在悬浮图标中开启「虚拟手柄」使用独立右键按钮。",
                    "『鬼畜王ランス』など右クリックを多用する作品では、2本指タップのほかに画面端の黒帯をタップして片手で右クリックできます。フローティングメニューから「仮想パッド」で専用ボタンも表示可能です。",
                    "For right-click-heavy games like Kichikuou Rance, you can tap the black bars on the screen edges with one hand, or enable the Virtual Pad from the floating menu for a dedicated Right-Click button."
                ),
                items = listOf(
                    TouchControlMapping(
                        gesture = t("单指点击 / 拖动", "1本指タップ / ドラッグ", "1-Finger Tap / Drag"),
                        replaces = t("鼠标左键 / 移动光标", "左クリック / カーソル移動", "Left Click / Move Cursor"),
                        detail = t(
                            "点击画面内选项、地图或按钮；按住拖动可连续移动光标或拉动滚动条。",
                            "画面内の選択肢やボタンを決定します。押したままドラッグでカーソル移動やスクロール操作ができます。",
                            "Tap choices, maps, or buttons inside the viewport; hold and drag to move the cursor or sliders."
                        )
                    ),
                    TouchControlMapping(
                        gesture = t("双指点击（支持双手）", "2本指タップ（両手対応）", "2-Finger Tap"),
                        replaces = t("鼠标右键 / 取消 / 返回", "右クリック / キャンセル / 戻る", "Right Click / Cancel / Back"),
                        detail = t(
                            "双指轻点画面触发右键。支持双手先后轻点，也可一手按住另一手连续点按来快速连点右键。",
                            "2本指でタップすると右クリックになります。片手を添えたままもう片方で連打して連続右クリックも可能です。",
                            "Tap with two fingers for right-click. Slightly staggered two-handed taps and hold-plus-tap rapid repeats are supported."
                        ),
                        emphasized = true
                    ),
                    TouchControlMapping(
                        gesture = t("点击画面外黑边", "画面外の黒帯をタップ", "Tap Black Screen Edges"),
                        replaces = t("鼠标右键 / 取消 / 返回", "右クリック / キャンセル / 戻る", "Right Click / Cancel / Back"),
                        detail = t(
                            "直接点按游戏画面四周的黑边即可单手触发右键，且不会移动当前鼠标位置。",
                            "ゲーム画面外の黒帯部分をタップするだけで片手右クリックでき、カーソル位置も動きません。",
                            "Tap the letterbox bars outside the game viewport for effortless one-handed right-click without moving the cursor."
                        ),
                        emphasized = true
                    ),
                    TouchControlMapping(
                        gesture = t("三指点击", "3本指タップ", "3-Finger Tap"),
                        replaces = t("鼠标中键 / 系统菜单", "中クリック / システムメニュー", "Middle Click / System Menu"),
                        detail = t(
                            "打开 System 3.5 内置菜单，可开关文本快进、调节音量、重置或退出游戏。",
                            "System 3.5 内蔵メニューを開き、メッセージスキップ・音量・リセット・終了を操作できます。",
                            "Opens the built-in System 3.5 popup menu (Message Skip, Sound Settings, Reset, Quit)."
                        )
                    ),
                    TouchControlMapping(
                        gesture = t("悬浮图标 / 虚拟手柄", "浮遊アイコン / 仮想パッド", "Floating Icon / Virtual Pad"),
                        replaces = t("Ctrl 快进 / 独立右键 / 自定义键位", "Ctrl早送り / 専用右クリック / キー配置", "Ctrl Skip / Dedicated Right-Click"),
                        detail = t(
                            "点击左上角悬浮图标可显示「Ctrl 快进键」、调节倍速，或开启「虚拟手柄」放置独立右键、方向键和快捷键。",
                            "左上のフローティングアイコンから「Ctrl早送り」「ゲーム速度」「仮想パッド（専用右クリック・方向キー）」を切り替えられます。",
                            "Tap the floating icon to show the Ctrl Skip pill, change game speed, or turn on the Virtual Pad with dedicated mouse and keyboard buttons."
                        )
                    ),
                    TouchControlMapping(
                        gesture = t("系统返回键", "戻るボタン / 戻るジェスチャー", "Android Back"),
                        replaces = t("退出游戏确认菜单", "ゲーム終了確認メニュー", "Quit Game Menu"),
                        detail = t(
                            "按下系统返回键或侧滑返回可弹出安全退出确认对话框。",
                            "端末の戻る操作でゲーム終了確認ダイアログを表示します。",
                            "Opens the quit confirmation dialog cleanly without abruptly closing the game."
                        )
                    )
                )
            )

            TouchGuideEngine.SYSTEM_4 -> TouchGuideSection(
                engine = engine,
                tabLabel = "System 4",
                subtitle = t(
                    "适用于《兰斯 01/02/03/06/战国兰斯/08/09/10》《多娜多娜》《夏娃年代记》等 System 4 作品",
                    "『ランス01〜10』『ドーナドーナ』『イブニクル』などの System 4 作品向け",
                    "For System 4 titles such as Rance 01–10, Dohna Dohna, and Evenicle"
                ),
                tipTitle = t("常用操作提示", "操作のヒント", "Quick Tip"),
                tipBody = t(
                    "在 System 4（Android）中，双指轻点为右键、双指上下滑为滚轮，点按画面外黑边会显示或隐藏「Ctrl 快进键」；也可在悬浮窗开启「虚拟手柄」放置独立右键与滚轮按钮。",
                    "Android 版 System 4 では2本指タップが右クリック、2本指スワイプがホイール、黒帯タップで「Ctrl早送り」の表示切替になります。フローティングメニューから仮想パッドも利用可能です。",
                    "In System 4 on Android, two-finger tap is Right-Click, two-finger vertical swipe scrolls the wheel, and tapping the black edges toggles the Ctrl Skip button."
                ),
                items = listOf(
                    TouchControlMapping(
                        gesture = t("单指点击 / 拖动", "1本指タップ / ドラッグ", "1-Finger Tap / Drag"),
                        replaces = t("鼠标左键 / 移动光标", "左クリック / カーソル移動", "Left Click / Move Cursor"),
                        detail = t(
                            "点击按钮、卡牌或选项；拖动可操作滚动条与拖拽界面；播放过场影片时按住屏幕约 1 秒可跳过。",
                            "ボタンや選択肢を決定します。ドラッグでスクロールや移動、ムービー再生中は約1秒長押しでスキップできます。",
                            "Tap buttons, cards, or choices; drag sliders and UI elements; hold for ~1 second during movies to skip."
                        )
                    ),
                    TouchControlMapping(
                        gesture = t("双指点击", "2本指タップ", "2-Finger Tap"),
                        replaces = t("鼠标右键 / 取消 / 隐藏对话", "右クリック / キャンセル / 枠消し", "Right Click / Cancel / Menu"),
                        detail = t(
                            "双指同时轻点屏幕（避免大幅滑动）即可触发右键，用于返回上一级、打开右键菜单或隐藏文本框。",
                            "2本指で軽くタップすると右クリックになり、キャンセル・メニュー表示・メッセージ枠非表示に使えます。",
                            "Tap with two fingers (without swiping) to trigger right-click for back/cancel, context menus, or hiding text."
                        ),
                        emphasized = true
                    ),
                    TouchControlMapping(
                        gesture = t("双指上下滑动", "2本指で上下スワイプ", "2-Finger Vertical Swipe"),
                        replaces = t("鼠标滚轮上 / 下", "マウスホイール上下", "Mouse Wheel Up / Down"),
                        detail = t(
                            "打开并浏览历史对话记录（Backlog），或滚动较长的列表界面。",
                            "バックログ（会話履歴）の表示・スクロールやリストの移動に使用します。",
                            "Scrolls the backlog (dialogue history) and scrollable lists."
                        )
                    ),
                    TouchControlMapping(
                        gesture = t("点击画面外黑边", "画面外の黒帯をタップ", "Tap Black Screen Edges"),
                        replaces = t("显示 / 隐藏 Ctrl 快进键", "Ctrl早送りボタンの表示切替", "Toggle Ctrl Skip Button"),
                        detail = t(
                            "点按画面两侧的黑边区域，可一键唤出或隐藏屏幕顶部的「Ctrl 快进」悬浮按钮。",
                            "ゲーム画面外の黒帯をタップすると、画面上の「Ctrl早送り」ボタンの表示/非表示を切り替えられます。",
                            "Tapping outside the game viewport toggles the on-screen Ctrl Skip pill."
                        )
                    ),
                    TouchControlMapping(
                        gesture = t("Ctrl 快进键 / 悬浮图标", "Ctrl早送り / 浮遊アイコン", "Ctrl Pill / Floating Icon"),
                        replaces = t("按住 Ctrl 快进 / 游戏倍速 / 虚拟手柄", "Ctrl長押し早送り / 倍速 / 仮想パッド", "Hold Ctrl Skip / Speed / Virtual Pad"),
                        detail = t(
                            "点按「Ctrl 快进」按钮可锁定或解除快进；点击左上角悬浮图标可调整倍速、字体大小或开启「虚拟手柄」。",
                            "「Ctrl早送り」でスキップを切替でき、左上の浮遊アイコンから倍速・文字サイズ・仮想パッドを開けます。",
                            "Tap the Ctrl pill to toggle fast-forward, or open the floating icon for Game Speed, Font Scale, and Virtual Pad."
                        )
                    ),
                    TouchControlMapping(
                        gesture = t("系统返回键", "戻るボタン / 戻るジェスチャー", "Android Back"),
                        replaces = t("退出确认对话框", "終了確認ダイアログ", "Quit Confirmation"),
                        detail = t(
                            "按下返回键可安全弹出退出确认提示，防止误触退出丢失进度。",
                            "戻る操作で終了確認ダイアログを表示し、誤終了を防ぎます。",
                            "Prompts before exiting so you do not lose unsaved progress."
                        )
                    )
                )
            )

            TouchGuideEngine.LEGACY_SYSTEM_3 -> TouchGuideSection(
                engine = engine,
                tabLabel = "System 1–3",
                subtitle = t(
                    "适用于《兰斯 1/2/3（原版）》《斗神都市》《人鱼 -萝子-》《D.P.S.》等早期 System 1–3 作品",
                    "『ランス1〜3（旧版）』『闘神都市』『人魚 -蘿子-』『D.P.S.』などの System 1–3 作品向け",
                    "For classic System 1–3 titles such as Rance 1–3, Toushin Toshi, Ningyo, and D.P.S."
                ),
                tipTitle = t("早期作品触屏说明", "初期作品のタッチ操作", "Classic Engine Tip"),
                tipBody = t(
                    "System 1–3 原生支持纯触屏操控：单指确认、双指或点击黑边取消，界面干净无需额外虚拟按键。",
                    "System 1〜3 はネイティブタッチ操作に対応しており、1本指で決定、2本指または黒帯タップでキャンセルできます。",
                    "System 1–3 uses direct native touch controls: single tap to confirm, two-finger tap or black-edge tap to cancel."
                ),
                items = listOf(
                    TouchControlMapping(
                        gesture = t("单指点击", "1本指タップ", "1-Finger Tap"),
                        replaces = t("鼠标左键 / Enter 确认", "左クリック / Enter 決定", "Left Click / Enter Confirm"),
                        detail = t(
                            "推进对话、确认指令或选择画面中的项目。",
                            "メッセージ送りやコマンドの決定に使用します。",
                            "Advances dialogue and confirms selections."
                        )
                    ),
                    TouchControlMapping(
                        gesture = t("双指点击", "2本指タップ", "2-Finger Tap"),
                        replaces = t("鼠标右键 / Space 取消", "右クリック / Space キャンセル", "Right Click / Space Cancel"),
                        detail = t(
                            "取消当前操作或返回上一级菜单。",
                            "操作のキャンセルや前のメニューへ戻る際に使用します。",
                            "Cancels the current action or goes back to the previous menu."
                        ),
                        emphasized = true
                    ),
                    TouchControlMapping(
                        gesture = t("点击画面外黑边", "画面外の黒帯をタップ", "Tap Black Screen Edges"),
                        replaces = t("鼠标右键 / Space 取消", "右クリック / Space キャンセル", "Right Click / Space Cancel"),
                        detail = t(
                            "在宽屏设备上直接点击左右黑边即可单手触发取消 / 右键。",
                            "画面左右の黒帯をタップして片手で右クリック/キャンセルできます。",
                            "Tap the letterbox black bars on either side for quick one-handed right-click/cancel."
                        ),
                        emphasized = true
                    ),
                    TouchControlMapping(
                        gesture = t("系统返回键", "戻るボタン / 戻るジェスチャー", "Android Back"),
                        replaces = t("退出游戏确认", "ゲーム終了確認", "Quit Game Dialog"),
                        detail = t(
                            "弹出退出游戏确认窗口。",
                            "ゲームの終了確認ダイアログを表示します。",
                            "Shows the quit confirmation dialog."
                        )
                    )
                )
            )
        }
    }

    fun dialogTitle(isZh: Boolean, isJa: Boolean): String =
        tr(isZh, isJa, "触屏操作说明", "タッチ操作ガイド", "Touch Controls Guide")

    fun showDialog(
        activity: Activity,
        initialEngine: TouchGuideEngine? = null,
        accentColor: Int? = null,
        onDialogCreated: ((AlertDialog) -> Unit)? = null
    ): AlertDialog {
        val themedCtx: Context = ContextThemeWrapper(
            AppSettings.wrapThemeContext(activity),
            AppSettings.resolveThemeRes(activity)
        )
        val locale = AppSettings.resolveLocale(activity)
        val isZh = locale.language.startsWith("zh")
        val isJa = locale.language.startsWith("ja")
        val density = themedCtx.resources.displayMetrics.density
        fun dp(v: Int): Int = (v * density).toInt()

        val rawAccent = accentColor ?: UiKit.primaryColor(themedCtx)
        val accent = UiKit.accentOnSurface(themedCtx, rawAccent)
        val onAccent = UiKit.contrastOn(accent)
        val textPrimary = themedCtx.getColor(R.color.ui_text_primary)
        val textSecondary = themedCtx.getColor(R.color.ui_text_secondary)
        val surfaceBg = UiKit.surfaceColor(themedCtx)
        val cardTonalBg = UiKit.btnTonalColor(themedCtx)
        val outlineColor = themedCtx.getColor(R.color.ui_outline)
        val dividerColor = themedCtx.getColor(R.color.ui_divider)

        var selectedEngine = initialEngine ?: TouchGuideEngine.SYSTEM_35
        val engines = listOf(
            TouchGuideEngine.SYSTEM_35,
            TouchGuideEngine.SYSTEM_4,
            TouchGuideEngine.LEGACY_SYSTEM_3
        )

        val root = LinearLayout(themedCtx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(16), dp(8), dp(16), dp(4))
        }

        // Segmented engine switcher row
        val tabBar = LinearLayout(themedCtx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(4), dp(4), dp(4), dp(4))
            background = GradientDrawable().apply {
                cornerRadius = dp(12).toFloat()
                setColor(cardTonalBg)
                setStroke(dp(1).coerceAtLeast(1), dividerColor)
            }
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                bottomMargin = dp(10)
            }
        }
        root.addView(tabBar)

        val scroll = ScrollView(themedCtx).apply {
            isVerticalScrollBarEnabled = true
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        }
        val contentHost = LinearLayout(themedCtx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, dp(2), 0, dp(6))
        }
        scroll.addView(contentHost)
        root.addView(scroll)

        val tabViews = mutableMapOf<TouchGuideEngine, TextView>()

        fun styleTabs() {
            for ((eng, tv) in tabViews) {
                val active = (eng == selectedEngine)
                tv.setTextColor(if (active) onAccent else textSecondary)
                tv.setTypeface(null, if (active) Typeface.BOLD else Typeface.NORMAL)
                tv.background = GradientDrawable().apply {
                    cornerRadius = dp(9).toFloat()
                    setColor(if (active) accent else Color.TRANSPARENT)
                }
            }
        }

        fun renderSection() {
            contentHost.removeAllViews()
            val section = sectionFor(selectedEngine, isZh, isJa)

            val subtitleTv = TextView(themedCtx).apply {
                text = section.subtitle
                setTextColor(textSecondary)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                setLineSpacing(dp(2).toFloat(), 1f)
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    bottomMargin = dp(10)
                }
            }
            contentHost.addView(subtitleTv)

            // Tip banner (prominently explains effortless right-click alternatives)
            val tipCard = LinearLayout(themedCtx).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(dp(12), dp(10), dp(12), dp(10))
                background = GradientDrawable().apply {
                    cornerRadius = dp(12).toFloat()
                    setColor(UiKit.withAlpha(accent, 24))
                    setStroke(dp(1).coerceAtLeast(1), UiKit.withAlpha(accent, 90))
                }
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    bottomMargin = dp(12)
                }
            }
            tipCard.addView(TextView(themedCtx).apply {
                text = section.tipTitle
                setTextColor(accent)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
                setTypeface(null, Typeface.BOLD)
            })
            tipCard.addView(TextView(themedCtx).apply {
                text = section.tipBody
                setTextColor(textPrimary)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                setLineSpacing(dp(2).toFloat(), 1f)
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = dp(4)
                }
            })
            contentHost.addView(tipCard)

            // Column header hint
            val headerRow = LinearLayout(themedCtx).apply {
                orientation = LinearLayout.HORIZONTAL
                setPadding(dp(4), 0, dp(4), dp(6))
            }
            headerRow.addView(TextView(themedCtx).apply {
                text = tr(isZh, isJa, "触屏手势 → 替代的基础操作", "タッチ操作 → 対応する基本操作", "Touch Gesture → Basic PC Action")
                setTextColor(textSecondary)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
                setTypeface(null, Typeface.BOLD)
            })
            contentHost.addView(headerRow)

            // Mapping cards
            for ((index, item) in section.items.withIndex()) {
                val card = LinearLayout(themedCtx).apply {
                    orientation = LinearLayout.VERTICAL
                    setPadding(dp(12), dp(10), dp(12), dp(10))
                    background = GradientDrawable().apply {
                        cornerRadius = dp(12).toFloat()
                        setColor(if (item.emphasized) UiKit.withAlpha(accent, 16) else surfaceBg)
                        setStroke(
                            dp(1).coerceAtLeast(1),
                            if (item.emphasized) UiKit.withAlpha(accent, 110) else outlineColor
                        )
                    }
                    layoutParams = LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    ).apply {
                        if (index > 0) topMargin = dp(8)
                    }
                }

                val gesturePill = TextView(themedCtx).apply {
                    text = item.gesture
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
                    setTypeface(null, Typeface.BOLD)
                    setTextColor(if (item.emphasized) onAccent else accent)
                    setPadding(dp(9), dp(3), dp(9), dp(3))
                    background = GradientDrawable().apply {
                        cornerRadius = dp(8).toFloat()
                        setColor(if (item.emphasized) accent else UiKit.withAlpha(accent, 28))
                    }
                    layoutParams = LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    )
                }
                card.addView(gesturePill)

                val replacesTv = TextView(themedCtx).apply {
                    text = "→  ${item.replaces}"
                    setTextColor(textPrimary)
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
                    setTypeface(null, Typeface.BOLD)
                    layoutParams = LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    ).apply {
                        topMargin = dp(6)
                    }
                }
                card.addView(replacesTv)

                val detailTv = TextView(themedCtx).apply {
                    text = item.detail
                    setTextColor(textSecondary)
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                    setLineSpacing(dp(2).toFloat(), 1f)
                    layoutParams = LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    ).apply {
                        topMargin = dp(4)
                    }
                }
                card.addView(detailTv)
                contentHost.addView(card)
            }

            scroll.post { scroll.scrollTo(0, 0) }
        }

        for (eng in engines) {
            val sec = sectionFor(eng, isZh, isJa)
            val tv = TextView(themedCtx).apply {
                text = sec.tabLabel
                gravity = Gravity.CENTER
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                setPadding(dp(8), dp(8), dp(8), dp(8))
                isClickable = true
                isFocusable = true
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
                setOnClickListener {
                    if (selectedEngine != eng) {
                        selectedEngine = eng
                        styleTabs()
                        renderSection()
                    }
                }
            }
            tabViews[eng] = tv
            tabBar.addView(tv)
        }

        styleTabs()
        renderSection()

        val dialog = AlertDialog.Builder(themedCtx)
            .setTitle(dialogTitle(isZh, isJa))
            .setView(root)
            .setPositiveButton(R.string.ok, null)
            .show()
        UiKit.tintAlertDialog(dialog, rawAccent)
        onDialogCreated?.invoke(dialog)
        return dialog
    }
}
