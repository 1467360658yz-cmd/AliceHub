package io.github.kichikuou.xsystem4

import android.app.AlertDialog
import android.app.Dialog
import android.content.ComponentCallbacks2
import android.content.Context
import android.content.res.ColorStateList
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.BlendMode
import android.graphics.BlendModeColorFilter
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.ImageDecoder
import android.graphics.Outline
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PixelFormat
import android.graphics.PorterDuff
import android.graphics.PorterDuffColorFilter
import android.graphics.RectF
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.LayerDrawable
import android.graphics.drawable.RippleDrawable
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.text.SpannableStringBuilder
import android.text.Spanned
import android.text.style.ReplacementSpan
import android.util.LruCache
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.view.ViewOutlineProvider
import android.widget.Button
import android.widget.CheckedTextView
import android.widget.CompoundButton
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.ImageButton
import android.widget.ImageView
import android.widget.ProgressBar
import android.widget.SeekBar
import android.widget.Switch
import android.widget.TextView
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.io.File
import java.lang.ref.WeakReference
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.LinkedBlockingDeque
import java.util.concurrent.ThreadFactory
import java.util.concurrent.ThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlin.math.pow
import kotlin.math.roundToInt

/**
 * Shared look-and-feel helpers for the launcher screens.
 *
 * The launcher only uses framework widgets (no AndroidX / Material Components), so the
 * pieces that cannot be expressed as static resources (per-game accent colors, status
 * chips, icon badges) are built here. Static colors always come from resources so that
 * they follow day/night automatically.
 */
interface GameAccentHost {
    fun activeGameAccentColor(): Int?
}

internal object UiKit {

    /** Semantic color pair (container + content) used by chips. */
    enum class Tone(val bgRes: Int, val fgRes: Int) {
        NEUTRAL(R.color.tone_neutral_bg, R.color.tone_neutral_fg),
        INFO(R.color.tone_info_bg, R.color.tone_info_fg),
        SUCCESS(R.color.tone_success_bg, R.color.tone_success_fg),
        WARNING(R.color.tone_warning_bg, R.color.tone_warning_fg),
        DANGER(R.color.tone_danger_bg, R.color.tone_danger_fg),
        PRIMARY(R.color.tone_primary_bg, R.color.tone_primary_fg),
        ENGINE_SYSTEM4(R.color.tone_engine_s4_bg, R.color.tone_engine_s4_fg),
        ENGINE_SYSTEM35(R.color.tone_engine_s35_bg, R.color.tone_engine_s35_fg),
        ENGINE_SYSTEM13(R.color.tone_engine_s13_bg, R.color.tone_engine_s13_fg),
    }

    class Chip(val label: CharSequence, val tone: Tone)

    fun dp(context: Context, value: Float): Float =
        value * context.resources.displayMetrics.density

    fun dpInt(context: Context, value: Int): Int =
        (value * context.resources.displayMetrics.density + 0.5f).toInt()

    fun isNight(context: Context): Boolean =
        (context.resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK) ==
            Configuration.UI_MODE_NIGHT_YES

    fun themeColor(context: Context, attrRes: Int, fallbackColorRes: Int): Int {
        val tv = TypedValue()
        return if (context.theme != null && context.theme.resolveAttribute(attrRes, tv, true)) {
            if (tv.resourceId != 0) context.getColor(tv.resourceId) else tv.data
        } else {
            context.getColor(fallbackColorRes)
        }
    }

    fun primaryColor(context: Context): Int = primaryColor(context, CustomPalette.activeTokens(context))
    private fun primaryColor(context: Context, custom: CustomPalette.Tokens?): Int =
        custom?.primary ?: themeColor(context, R.attr.uiPrimary, R.color.ui_primary)
    fun onPrimaryColor(context: Context): Int =
        CustomPalette.activeTokens(context)?.onPrimary ?: themeColor(context, R.attr.uiOnPrimary, R.color.ui_on_primary)
    fun bgColor(context: Context): Int =
        CustomPalette.activeTokens(context)?.bg ?: themeColor(context, R.attr.uiBg, R.color.ui_bg)
    fun surfaceColor(context: Context): Int = surfaceColor(context, CustomPalette.activeTokens(context))
    private fun surfaceColor(context: Context, custom: CustomPalette.Tokens?): Int =
        custom?.surface ?: themeColor(context, R.attr.uiSurface, R.color.ui_surface)
    fun surfaceVariantColor(context: Context): Int =
        CustomPalette.activeTokens(context)?.surfaceVariant ?: themeColor(context, R.attr.uiSurfaceVariant, R.color.ui_surface_variant)
    fun surfaceDialogColor(context: Context): Int =
        CustomPalette.activeTokens(context)?.surfaceDialog ?: themeColor(context, R.attr.uiSurfaceDialog, R.color.ui_surface_dialog)
    fun btnTonalColor(context: Context): Int =
        CustomPalette.activeTokens(context)?.btnTonal ?: themeColor(context, R.attr.uiBtnTonal, R.color.ui_btn_tonal)
    fun primaryToneBgColor(context: Context): Int = primaryToneBgColor(context, CustomPalette.activeTokens(context))
    private fun primaryToneBgColor(context: Context, custom: CustomPalette.Tokens?): Int =
        custom?.tonePrimaryBg ?: themeColor(context, R.attr.tonePrimaryBg, R.color.tone_primary_bg)
    fun primaryToneFgColor(context: Context): Int = primaryToneFgColor(context, CustomPalette.activeTokens(context))
    private fun primaryToneFgColor(context: Context, custom: CustomPalette.Tokens?): Int =
        custom?.tonePrimaryFg ?: themeColor(context, R.attr.tonePrimaryFg, R.color.tone_primary_fg)

    /** Resolve once per list adapter. No Activity or View is retained. */
    class ListColors(context: Context, custom: CustomPalette.Tokens? = CustomPalette.activeTokens(context)) {
        val night = isNight(context)
        val primary = primaryColor(context, custom)
        val surface = surfaceColor(context, custom)
        val primaryToneBg = primaryToneBgColor(context, custom)
        val primaryToneFg = primaryToneFgColor(context, custom)
    }

    private const val DARK_INK = 0xFF10141C.toInt()
    private const val DARK_RIPPLE_ON_COLOR = 0x2610141C
    private const val LIGHT_SURFACE_PASS_CONTRAST = 4.75f
    private const val LIGHT_SURFACE_TARGET_CONTRAST = 5.15f
    private const val DARK_SURFACE_PASS_CONTRAST = 6.5f
    private const val DARK_SURFACE_TARGET_CONTRAST = 6.8f
    private const val DEFAULT_DARK_SURFACE = 0xFF181B21.toInt()

    fun withAlpha(color: Int, alpha: Int): Int =
        (color and 0x00FFFFFF) or (alpha.coerceIn(0, 255) shl 24)

    private fun opaqueRgb(color: Int): Int =
        (color and 0x00FFFFFF) or 0xFF000000.toInt()

    fun blend(from: Int, to: Int, ratio: Float): Int {
        val clamped = ratio.coerceIn(0f, 1f)
        val inv = 1f - clamped
        return Color.rgb(
            (Color.red(from) * inv + Color.red(to) * clamped).roundToInt(),
            (Color.green(from) * inv + Color.green(to) * clamped).roundToInt(),
            (Color.blue(from) * inv + Color.blue(to) * clamped).roundToInt()
        )
    }

    fun relativeLuminance(color: Int): Float {
        fun linearize(channel: Int): Float {
            val c = channel / 255f
            return if (c <= 0.04045f) c / 12.92f else ((c + 0.055f) / 1.055f).toDouble().pow(2.4).toFloat()
        }
        return 0.2126f * linearize(Color.red(color)) +
            0.7152f * linearize(Color.green(color)) +
            0.0722f * linearize(Color.blue(color))
    }

    fun contrastRatio(fg: Int, bg: Int): Float {
        val l1 = relativeLuminance(fg)
        val l2 = relativeLuminance(bg)
        val hi = maxOf(l1, l2)
        val lo = minOf(l1, l2)
        return (hi + 0.05f) / (lo + 0.05f)
    }

    /**
     * Adjusts [accent] so it meets [targetContrast] against [background].
     *
     * Colors that already reach [passThroughContrast] are returned unchanged, making the helper
     * idempotent whenever [targetContrast] >= [passThroughContrast]. When darkening bright yellows
     * for light surfaces, a gentle warm hue shift (Bezold-Brucke compensation) turns lemon/yellow
     * into rich golden-amber instead of muddy olive-green.
     */
    fun tuneAccentForBackground(
        accent: Int,
        background: Int,
        darkBackground: Boolean,
        targetContrast: Float,
        passThroughContrast: Float = targetContrast
    ): Int {
        val opaque = opaqueRgb(accent)
        val opaqueBg = opaqueRgb(background)
        if (contrastRatio(opaque, opaqueBg) >= passThroughContrast) {
            return opaque
        }

        val hsv = FloatArray(3)
        Color.colorToHSV(opaque, hsv)
        val hDeg = hsv[0]
        val sat = hsv[1]
        val value = hsv[2]
        val scratch = FloatArray(3)

        if (!darkBackground) {
            fun candidate(v: Float): Int {
                val drop = (value - v).coerceAtLeast(0f)
                var hAdj = hDeg
                var sAdj = sat
                if (sat >= 0.25f && hDeg in 38f..72f) {
                    val weight = if (hDeg <= 55f) (hDeg - 38f) / 17f else (72f - hDeg) / 17f
                    val shift = (drop * 32f).coerceAtMost(14f) * weight
                    hAdj = (hDeg - shift).coerceAtLeast(34f)
                    sAdj = (sat + drop * 0.45f * weight).coerceAtMost(1f)
                } else if (sat >= 0.25f) {
                    sAdj = (sat + drop * 0.25f).coerceAtMost(0.95f)
                }
                scratch[0] = hAdj
                scratch[1] = sAdj
                scratch[2] = v
                return Color.HSVToColor(scratch)
            }

            var lo = 0f
            var hi = value
            repeat(18) {
                val mid = (lo + hi) * 0.5f
                if (contrastRatio(candidate(mid), opaqueBg) >= targetContrast) {
                    lo = mid
                } else {
                    hi = mid
                }
            }
            return candidate(lo)
        } else {
            val targetV = maxOf(value, 0.96f)
            fun candidate(t: Float): Int {
                val vAdj = value + (targetV - value) * (t * 2f).coerceAtMost(1f)
                val desat = ((t - 0.35f) / 0.65f).coerceIn(0f, 1f) * 0.85f
                scratch[0] = hDeg
                scratch[1] = sat * (1f - desat)
                scratch[2] = vAdj.coerceIn(0f, 1f)
                return Color.HSVToColor(scratch)
            }

            var lo = 0f
            var hi = 1f
            repeat(18) {
                val mid = (lo + hi) * 0.5f
                if (contrastRatio(candidate(mid), opaqueBg) >= targetContrast) {
                    hi = mid
                } else {
                    lo = mid
                }
            }
            return candidate(hi)
        }
    }

    /**
     * A game's accent color tuned for use as a foreground (icons, text, switches, dialog buttons)
     * on the current surface: darkens bright accents (such as yellow) in light mode and lifts
     * deep accents in dark mode so readability always stays high.
     */
    fun accentOnSurface(context: Context, accent: Int): Int {
        val night = isNight(context)
        val surface = surfaceColor(context)
        return if (night) {
            tuneAccentForBackground(
                accent = accent,
                background = surface,
                darkBackground = true,
                targetContrast = DARK_SURFACE_TARGET_CONTRAST,
                passThroughContrast = DARK_SURFACE_PASS_CONTRAST
            )
        } else {
            tuneAccentForBackground(
                accent = accent,
                background = surface,
                darkBackground = false,
                targetContrast = LIGHT_SURFACE_TARGET_CONTRAST,
                passThroughContrast = LIGHT_SURFACE_PASS_CONTRAST
            )
        }
    }

    /** Tunes an accent for always-dark surfaces regardless of system day/night mode. */
    fun accentOnDarkSurface(accent: Int, darkSurface: Int = DEFAULT_DARK_SURFACE): Int =
        tuneAccentForBackground(
            accent = accent,
            background = darkSurface,
            darkBackground = true,
            targetContrast = DARK_SURFACE_TARGET_CONTRAST,
            passThroughContrast = DARK_SURFACE_PASS_CONTRAST
        )

    fun contrastOn(color: Int): Int {
        val opaque = opaqueRgb(color)
        val whiteContrast = contrastRatio(Color.WHITE, opaque)
        val darkContrast = contrastRatio(DARK_INK, opaque)
        return if (whiteContrast >= 3.5f || whiteContrast >= darkContrast) Color.WHITE else DARK_INK
    }

    fun resolveGameAccentColor(
        context: Context,
        gameId: String?,
        gameDir: File? = null,
        dirName: String? = null,
        saveDir: File? = null
    ): Int {
        val resolvedId = gameId?.takeIf { it.isNotBlank() }
            ?: if (gameDir != null || !dirName.isNullOrBlank() || saveDir != null) {
                GameCatalog.classifyDirectory(
                    gameDir = gameDir,
                    dirName = dirName ?: "",
                    saveDir = saveDir,
                    displayName = dirName ?: ""
                )
            } else {
                null
            }
        return if (!resolvedId.isNullOrBlank()) {
            GameCatalog.descriptorFor(context, resolvedId).accentColor
        } else {
            primaryColor(context)
        }
    }

    fun tintSwitch(sw: Switch, accent: Int) {
        sw.showText = false
        val ctx = sw.context
        val onColor = accentOnSurface(ctx, accent)
        val states = arrayOf(
            intArrayOf(android.R.attr.state_checked),
            intArrayOf(-android.R.attr.state_checked)
        )
        val offThumb = if (isNight(ctx)) 0xFF9CA3B4.toInt() else 0xFFECEEF3.toInt()
        val offTrack = if (isNight(ctx)) 0xFF343946.toInt() else 0xFFB8BDC9.toInt()
        sw.thumbTintList = ColorStateList(states, intArrayOf(onColor, offThumb))
        sw.trackTintList = ColorStateList(states, intArrayOf(withAlpha(onColor, 0x66), offTrack))
    }

    fun tintSeekBar(sb: SeekBar, accent: Int) {
        val ctx = sb.context
        val onColor = accentOnSurface(ctx, accent)
        sb.thumbTintList = ColorStateList.valueOf(onColor)
        sb.progressTintList = ColorStateList.valueOf(onColor)
        sb.progressBackgroundTintList = ColorStateList.valueOf(
            withAlpha(onColor, if (isNight(ctx)) 0x3A else 0x26)
        )
    }

    /**
     * Tints an already-shown [AlertDialog]'s action buttons, single/multi-choice list checkmarks,
     * and standard interactive widgets inside its custom view to follow a per-game [accent] color.
     */
    fun tintAlertDialog(dialog: AlertDialog, accent: Int): AlertDialog {
        HighRefreshRate.apply(dialog)
        val ctx = dialog.context
        val onColor = accentOnSurface(ctx, accent)
        val disabledColor = ctx.getColor(R.color.ui_text_disabled)
        val uncheckedColor = ctx.getColor(R.color.ui_text_secondary)
        val dangerColor = ctx.getColor(R.color.tone_danger_fg)

        val btnColors = ColorStateList(
            arrayOf(intArrayOf(-android.R.attr.state_enabled), IntArray(0)),
            intArrayOf(disabledColor, onColor)
        )
        for (which in intArrayOf(
            AlertDialog.BUTTON_POSITIVE,
            AlertDialog.BUTTON_NEGATIVE,
            AlertDialog.BUTTON_NEUTRAL
        )) {
            val btn = dialog.getButton(which) ?: continue
            if (btn.currentTextColor != dangerColor) {
                btn.setTextColor(btnColors)
            }
        }

        val checkTint = ColorStateList(
            arrayOf(intArrayOf(android.R.attr.state_checked), IntArray(0)),
            intArrayOf(onColor, uncheckedColor)
        )
        val editTint = ColorStateList(
            arrayOf(intArrayOf(android.R.attr.state_focused), IntArray(0)),
            intArrayOf(onColor, ctx.getColor(R.color.ui_text_tertiary))
        )

        fun tintViewTree(view: View) {
            when (view) {
                is CheckedTextView -> {
                    view.checkMarkTintList = checkTint
                    view.compoundDrawableTintList = checkTint
                }
                is Switch -> tintSwitch(view, accent)
                is CompoundButton -> view.buttonTintList = checkTint
                is SeekBar -> tintSeekBar(view, accent)
                is ProgressBar -> {
                    val tint = ColorStateList.valueOf(onColor)
                    view.progressTintList = tint
                    view.indeterminateTintList = tint
                }
                is EditText -> {
                    view.backgroundTintList = editTint
                    view.highlightColor = withAlpha(onColor, 0x4D)
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                        view.textCursorDrawable?.mutate()?.setTint(onColor)
                    }
                }
            }
            if (view is ViewGroup) {
                for (i in 0 until view.childCount) {
                    tintViewTree(view.getChildAt(i))
                }
            }
        }

        dialog.listView?.let { lv ->
            tintViewTree(lv)
            lv.setOnHierarchyChangeListener(object : ViewGroup.OnHierarchyChangeListener {
                override fun onChildViewAdded(parent: View?, child: View?) {
                    if (child != null) tintViewTree(child)
                }

                override fun onChildViewRemoved(parent: View?, child: View?) {}
            })
        }

        dialog.findViewById<ViewGroup>(android.R.id.custom)?.let(::tintViewTree)
        return dialog
    }

    private fun tonalTintBackground(surface: Int, accent: Int, fg: Int, night: Boolean, lightRatio: Float, darkRatio: Float): Int {
        val opaqueAccent = opaqueRgb(accent)
        return if (night) {
            val tintBase = if (contrastRatio(opaqueAccent, surface) < 2.0f) fg else opaqueAccent
            blend(surface, tintBase, darkRatio)
        } else {
            val baseContrast = contrastRatio(opaqueAccent, surface)
            when {
                baseContrast < 1.25f -> blend(surface, fg, lightRatio)
                baseContrast < 2.2f -> blend(surface, blend(opaqueAccent, fg, 0.25f), (lightRatio + 0.03f).coerceAtMost(0.18f))
                else -> blend(surface, opaqueAccent, lightRatio)
            }
        }
    }

    private fun tonalAccentButtonBackground(ctx: Context, accent: Int, onColor: Int): Drawable {
        val night = isNight(ctx)
        val surface = surfaceColor(ctx)
        val radius = ctx.resources.getDimension(R.dimen.ui_radius_button)
        val bgTint = tonalTintBackground(surface, accent, onColor, night, lightRatio = 0.11f, darkRatio = 0.22f)
        val bgStates = android.graphics.drawable.StateListDrawable().apply {
            addState(
                intArrayOf(-android.R.attr.state_enabled),
                GradientDrawable().apply {
                    cornerRadius = radius
                    setColor(ctx.getColor(R.color.ui_btn_disabled))
                }
            )
            addState(
                IntArray(0),
                GradientDrawable().apply {
                    cornerRadius = radius
                    setColor(bgTint)
                }
            )
        }
        return RippleDrawable(
            ColorStateList.valueOf(ctx.getColor(R.color.ui_ripple)), bgStates, null
        )
    }

    fun styleTonalAccentButton(button: Button, accent: Int) {
        val ctx = button.context
        val onColor = accentOnSurface(ctx, accent)
        button.background = tonalAccentButtonBackground(ctx, accent, onColor)
        button.setTextColor(
            ColorStateList(
                arrayOf(intArrayOf(-android.R.attr.state_enabled), IntArray(0)),
                intArrayOf(ctx.getColor(R.color.ui_text_disabled), onColor)
            )
        )
    }

    fun styleTonalAccentImageButton(button: ImageButton, accent: Int) {
        val ctx = button.context
        val onColor = accentOnSurface(ctx, accent)
        button.background = tonalAccentButtonBackground(ctx, accent, onColor)
        button.setColorFilter(onColor)
    }

    /** Solid filled accent CTA button with contrast-aware foreground/ripple and disabled state. */
    fun styleFilledAccentButton(button: Button, accent: Int) {
        val ctx = button.context
        val opaque = opaqueRgb(accent)
        val fgColor = contrastOn(opaque)
        val radius = ctx.resources.getDimension(R.dimen.ui_radius_button)
        val bgStates = android.graphics.drawable.StateListDrawable().apply {
            addState(
                intArrayOf(-android.R.attr.state_enabled),
                GradientDrawable().apply {
                    cornerRadius = radius
                    setColor(ctx.getColor(R.color.ui_btn_disabled))
                }
            )
            addState(
                IntArray(0),
                GradientDrawable().apply {
                    cornerRadius = radius
                    setColor(opaque)
                }
            )
        }
        val rippleColor = if (fgColor == Color.WHITE) {
            ctx.getColor(R.color.ui_ripple_on_color)
        } else {
            DARK_RIPPLE_ON_COLOR
        }
        button.background = RippleDrawable(
            ColorStateList.valueOf(rippleColor), bgStates, null
        )
        button.setTextColor(
            ColorStateList(
                arrayOf(intArrayOf(-android.R.attr.state_enabled), IntArray(0)),
                intArrayOf(ctx.getColor(R.color.ui_text_disabled), fgColor)
            )
        )
    }

    /** Tints a progress [Dialog]'s spinners, horizontal progress bars, and non-danger action buttons. */
    fun tintProgressDialog(dialog: Dialog, accent: Int): Dialog {
        HighRefreshRate.apply(dialog)
        val ctx = dialog.context
        val onColor = accentOnSurface(ctx, accent)
        val dangerColor = ctx.getColor(R.color.tone_danger_fg)
        val disabledColor = ctx.getColor(R.color.ui_text_disabled)
        val progressTint = ColorStateList.valueOf(onColor)
        val btnColors = ColorStateList(
            arrayOf(intArrayOf(-android.R.attr.state_enabled), IntArray(0)),
            intArrayOf(disabledColor, onColor)
        )

        fun tintTree(view: View) {
            when (view) {
                is ProgressBar -> {
                    view.progressTintList = progressTint
                    view.indeterminateTintList = progressTint
                    (view.progressDrawable?.mutate() as? LayerDrawable)
                        ?.findDrawableByLayerId(android.R.id.progress)
                        ?.setTint(onColor)
                }
                is Button -> {
                    if (view.currentTextColor != dangerColor) {
                        view.setTextColor(btnColors)
                    }
                }
            }
            if (view is ViewGroup) {
                for (i in 0 until view.childCount) {
                    tintTree(view.getChildAt(i))
                }
            }
        }

        dialog.window?.decorView?.let(::tintTree)
        return dialog
    }

    /** Surface/tonal background + crisp danger label button with subtle danger-tinted border. */
    fun styleWhiteDangerButton(button: Button) {
        val ctx = button.context
        val night = isNight(ctx)
        val radius = ctx.resources.getDimension(R.dimen.ui_radius_button)
        val dangerFg = ctx.getColor(R.color.tone_danger_fg)
        val surfaceBg = if (night) {
            ctx.getColor(R.color.tone_danger_bg)
        } else {
            surfaceColor(ctx)
        }
        val borderColor = withAlpha(dangerFg, if (night) 0x55 else 0x44)
        val bgStates = android.graphics.drawable.StateListDrawable().apply {
            addState(
                intArrayOf(-android.R.attr.state_enabled),
                GradientDrawable().apply {
                    cornerRadius = radius
                    setColor(ctx.getColor(R.color.ui_btn_disabled))
                }
            )
            addState(
                IntArray(0),
                GradientDrawable().apply {
                    cornerRadius = radius
                    setColor(surfaceBg)
                    setStroke(dpInt(ctx, 1).coerceAtLeast(1), borderColor)
                }
            )
        }
        button.background = RippleDrawable(
            ColorStateList.valueOf(ctx.getColor(R.color.ui_ripple)), bgStates, null
        )
        button.setTextColor(
            ColorStateList(
                arrayOf(intArrayOf(-android.R.attr.state_enabled), IntArray(0)),
                intArrayOf(ctx.getColor(R.color.ui_text_disabled), dangerFg)
            )
        )
    }

    private fun chipStrokeWidth(context: Context): Int =
        (0.75f * context.resources.displayMetrics.density).roundToInt().coerceAtLeast(1)

    fun chipStrokeColor(fg: Int, night: Boolean): Int =
        withAlpha(fg, if (night) 0x42 else 0x2A)

    fun styleAccentChip(view: TextView, accent: Int, dot: Boolean = false) {
        val ctx = view.context
        val night = isNight(ctx)
        val surface = surfaceColor(ctx)
        val surfaceFg = accentOnSurface(ctx, accent)
        val bg = tonalTintBackground(surface, accent, surfaceFg, night, lightRatio = 0.15f, darkRatio = 0.30f)
        val fg = tuneAccentForBackground(
            accent = accent,
            background = bg,
            darkBackground = night,
            targetContrast = if (night) 4.8f else 4.75f,
            passThroughContrast = 4.5f
        )
        view.setTextColor(fg)
        view.background = GradientDrawable().apply {
            cornerRadius = dp(ctx, 100f)
            setColor(bg)
            setStroke(chipStrokeWidth(ctx), chipStrokeColor(fg, night))
        }
        if (dot) {
            val dotDrawable = ctx.getDrawable(R.drawable.chip_dot)!!.mutate()
            dotDrawable.setTint(fg)
            view.setCompoundDrawablesRelativeWithIntrinsicBounds(dotDrawable, null, null, null)
            view.compoundDrawablePadding = dpInt(ctx, 5)
        } else {
            view.setCompoundDrawablesRelative(null, null, null, null)
        }
    }

    /** Pill-shaped status/tag chip. With [dot], a small leading status dot is shown. */
    fun styleChip(view: TextView, tone: Tone, dot: Boolean = false) =
        styleChip(view, tone, dot, colors = null)

    fun styleChip(view: TextView, tone: Tone, dot: Boolean, colors: ListColors?) {
        val ctx = view.context
        val night = colors?.night ?: isNight(ctx)
        val fg: Int
        val bg: Int
        if (tone == Tone.PRIMARY) {
            fg = colors?.primaryToneFg ?: primaryToneFgColor(ctx)
            bg = colors?.primaryToneBg ?: primaryToneBgColor(ctx)
        } else {
            fg = ctx.getColor(tone.fgRes)
            bg = ctx.getColor(tone.bgRes)
        }
        if (view.currentTextColor != fg) {
            view.setTextColor(fg)
        }
        val radius = dp(ctx, 100f)
        val strokeWidth = chipStrokeWidth(ctx)
        val strokeColor = chipStrokeColor(fg, night)
        val existingBg = (view.background as? GradientDrawable)?.mutate() as? GradientDrawable
        if (existingBg != null) {
            if (existingBg.cornerRadius != radius) existingBg.cornerRadius = radius
            if (existingBg.color?.defaultColor != bg) existingBg.setColor(bg)
            existingBg.setStroke(strokeWidth, strokeColor)
            if (view.background !== existingBg) view.background = existingBg
        } else {
            view.background = GradientDrawable().apply {
                cornerRadius = radius
                setColor(bg)
                setStroke(strokeWidth, strokeColor)
            }
        }
        val existingDot = view.compoundDrawablesRelative[0]
        if (dot) {
            if (existingDot != null) {
                existingDot.mutate().setTint(fg)
            } else {
                val dotDrawable = ctx.getDrawable(R.drawable.chip_dot)!!.mutate()
                dotDrawable.setTint(fg)
                view.setCompoundDrawablesRelativeWithIntrinsicBounds(dotDrawable, null, null, null)
                view.compoundDrawablePadding = dpInt(ctx, 5)
            }
        } else if (existingDot != null) {
            view.setCompoundDrawablesRelative(null, null, null, null)
        }
    }

    /** Interactive pill filter chip for the launcher category strip. */
    fun styleFilterChip(view: TextView, selected: Boolean) {
        val ctx = view.context
        val shape = GradientDrawable().apply {
            cornerRadius = dp(ctx, 100f)
            if (selected) {
                setColor(primaryColor(ctx))
            } else {
                setColor(surfaceColor(ctx))
                setStroke(dpInt(ctx, 1).coerceAtLeast(1), ctx.getColor(R.color.ui_outline))
            }
        }
        val rippleColor = ctx.getColor(if (selected) R.color.ui_ripple_on_color else R.color.ui_ripple)
        view.background = RippleDrawable(ColorStateList.valueOf(rippleColor), shape, null)
        view.setTextColor(if (selected) onPrimaryColor(ctx) else ctx.getColor(R.color.ui_text_secondary))
        view.isSelected = selected
    }

    /** Binds up to three trailing chips of a `list_item_entry` row; unused slots are hidden. */
    fun bindChips(row: View, chips: List<Chip>) {
        val ids = intArrayOf(R.id.chip1, R.id.chip2, R.id.chip3)
        for ((index, id) in ids.withIndex()) {
            val view = row.findViewById<TextView>(id) ?: continue
            val chip = chips.getOrNull(index)
            if (chip == null) {
                view.visibility = View.GONE
            } else {
                view.visibility = View.VISIBLE
                view.text = chip.label
                styleChip(view, chip.tone)
            }
        }
    }

    /**
     * Card surface with a soft wash of the game's accent color fading out from the start
     * edge. When [clickable], the card also shows a ripple bounded by its rounded shape.
     */
    fun accentCard(context: Context, accent: Int, radiusRes: Int, clickable: Boolean): Drawable =
        AccentCard(context, accent, radiusRes, clickable).background

    private val accentWashFilterCache = LruCache<Int, ColorFilter>(128)

    private fun accentWashColorFilter(accent: Int): ColorFilter {
        val rgb = opaqueRgb(accent)
        synchronized(accentWashFilterCache) {
            accentWashFilterCache.get(rgb)
        }?.let { return it }
        val filter: ColorFilter = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            BlendModeColorFilter(rgb, BlendMode.SRC_IN)
        } else {
            @Suppress("DEPRECATION")
            PorterDuffColorFilter(rgb, PorterDuff.Mode.SRC_IN)
        }
        synchronized(accentWashFilterCache) {
            accentWashFilterCache.put(rgb, filter)
        }
        return filter
    }

    /**
     * One instance per row. Keeps an immutable white-alpha linear gradient and swaps only a
     * cached SRC_IN ColorFilter so row recycling never reallocates native LinearGradient shaders.
     */
    class AccentCard(context: Context, accent: Int, radiusRes: Int, clickable: Boolean, colors: ListColors? = null) {
        private val washAlpha = if (isNight(context)) 0x30 else 0x1C
        private val wash = GradientDrawable(
            GradientDrawable.Orientation.LEFT_RIGHT,
            intArrayOf(withAlpha(Color.WHITE, washAlpha), 0x00FFFFFF, 0x00FFFFFF)
        )
        private var currentAccent = accent
        val background: Drawable

        init {
            val radius = context.resources.getDimension(radiusRes)
            val fill = colors?.surface ?: surfaceColor(context)
            val surface = GradientDrawable().apply {
                cornerRadius = radius
                setColor(fill)
                setStroke(dpInt(context, 1), context.getColor(R.color.ui_outline))
            }
            wash.cornerRadius = radius
            wash.colorFilter = accentWashColorFilter(accent)
            val layers = LayerDrawable(arrayOf<Drawable>(surface, wash))
            background = if (clickable) {
                RippleDrawable(ColorStateList.valueOf(context.getColor(R.color.ui_ripple)), layers, null)
            } else {
                layers
            }
        }

        fun setAccent(accent: Int) {
            if (currentAccent == accent) return
            currentAccent = accent
            wash.colorFilter = accentWashColorFilter(accent)
        }
    }

    internal const val MIN_BUILT_IN_ICON_PX = 64
    internal const val MAX_BUILT_IN_ICON_PX = 192

    internal fun computeBuiltInIconCacheBudgetKb(maxHeapKb: Long): Int {
        val safeHeapKb = maxHeapKb.coerceAtLeast(32L * 1024L)
        // With RGB_565 hardware bitmaps capped at 192px, all 173 built-in icons take ~12.6 MB
        // (up to ~17 MB with GPU stride alignment). Sizing to 8–32 MB (heap/6, giving 21–32 MB
        // on 128–256 MB+ devices) avoids cyclic LRU thrashing across the full catalog.
        return (safeHeapKb / 6L).toInt().coerceIn(8 * 1024, 32 * 1024)
    }

    internal fun normalizeBuiltInIconTargetPx(targetPx: Int): Int =
        targetPx.coerceIn(MIN_BUILT_IN_ICON_PX, MAX_BUILT_IN_ICON_PX)

    internal fun computeIconSampleSize(srcWidth: Int, srcHeight: Int, targetPx: Int): Int {
        val safeTarget = targetPx.coerceAtLeast(1)
        if (srcWidth <= 0 || srcHeight <= 0) return 1
        var sampleSize = 1
        while ((srcWidth / (sampleSize * 2)) >= safeTarget && (srcHeight / (sampleSize * 2)) >= safeTarget) {
            sampleSize *= 2
        }
        return sampleSize
    }

    internal class LifoTaskQueue<E : Any> : LinkedBlockingDeque<E>() {
        override fun offer(e: E): Boolean = super.offerFirst(e)
        override fun offer(e: E, timeout: Long, unit: TimeUnit): Boolean = super.offerFirst(e, timeout, unit)
        override fun add(element: E): Boolean {
            super.addFirst(element)
            return true
        }
        override fun put(e: E) = super.putFirst(e)
        override fun take(): E = super.takeFirst()
        override fun poll(): E? = super.pollFirst()
        override fun poll(timeout: Long, unit: TimeUnit): E? = super.pollFirst(timeout, unit)
        override fun peek(): E? = super.peekFirst()
    }

    private class IconFrameState(
        var radius: Float,
        val placeholder: GradientDrawable,
    )

    private class PendingIconBind(
        val frameRef: WeakReference<View>,
        val iconRef: WeakReference<ImageView>,
        val bindKey: String,
        val resId: Int,
        val pad: Int,
        val frameColor: Int,
        val radius: Float,
    )

    private val builtInIconCacheKb: Int =
        computeBuiltInIconCacheBudgetKb(Runtime.getRuntime().maxMemory() / 1024L)

    private val builtInIconCache = object : LruCache<String, Bitmap>(builtInIconCacheKb) {
        override fun sizeOf(key: String, value: Bitmap): Int =
            runCatching { value.allocationByteCount / 1024 }
                .getOrElse { (value.width * value.height * 4) / 1024 }
                .coerceAtLeast(1)
    }

    private val trimCallbackLock = Any()
    @Volatile
    private var registeredTrimAppCtxRef: WeakReference<Context>? = null

    /**
     * Releases strong references to cached launcher icon bitmaps (built-in up to 32 MiB +
     * custom game icons up to 8 MiB). Does not call Bitmap.recycle() so any currently-visible
     * ImageView remains safe across process/UI backgrounding.
     */
    fun clearIconCaches() {
        synchronized(builtInIconCache) {
            builtInIconCache.evictAll()
        }
        Item.clearIconBitmapCache()
    }

    /**
     * Responds to Android memory trim signals so launching `:game` (`TRIM_MEMORY_UI_HIDDEN`) or
     * system RAM pressure (`TRIM_MEMORY_RUNNING_LOW`+, `TRIM_MEMORY_BACKGROUND`+) frees up to
     * ~40 MiB of launcher hardware icon bitmaps immediately.
     */
    fun trimMemory(level: Int) {
        when {
            level >= ComponentCallbacks2.TRIM_MEMORY_RUNNING_LOW -> {
                // Covers TRIM_MEMORY_RUNNING_LOW (10), TRIM_MEMORY_RUNNING_CRITICAL (15),
                // TRIM_MEMORY_UI_HIDDEN (20), TRIM_MEMORY_BACKGROUND (40),
                // TRIM_MEMORY_MODERATE (60), and TRIM_MEMORY_COMPLETE (80).
                clearIconCaches()
            }
            level >= ComponentCallbacks2.TRIM_MEMORY_RUNNING_MODERATE -> {
                synchronized(builtInIconCache) {
                    builtInIconCache.trimToSize(builtInIconCache.maxSize() / 2)
                }
                Item.trimIconBitmapCache(level)
            }
        }
    }

    internal fun ensureTrimMemoryRegistered(context: Context) {
        val appCtx = context.applicationContext ?: return
        if (registeredTrimAppCtxRef?.get() === appCtx) return
        synchronized(trimCallbackLock) {
            if (registeredTrimAppCtxRef?.get() === appCtx) return
            try {
                appCtx.registerComponentCallbacks(object : ComponentCallbacks2 {
                    override fun onConfigurationChanged(newConfig: Configuration) = Unit
                    override fun onLowMemory() {
                        clearIconCaches()
                    }
                    override fun onTrimMemory(level: Int) {
                        trimMemory(level)
                    }
                })
                registeredTrimAppCtxRef = WeakReference(appCtx)
            } catch (_: Throwable) {
            }
        }
    }

    internal fun builtInIconCacheSizeKbForTest(): Int =
        synchronized(builtInIconCache) { builtInIconCache.size() }

    internal fun putBuiltInIconForTest(resId: Int, targetPx: Int, bitmap: Bitmap) {
        val clampedPx = normalizeBuiltInIconTargetPx(targetPx)
        val cacheKey = builtInIconCacheKey(resId, clampedPx)
        synchronized(builtInIconCache) {
            builtInIconCache.put(cacheKey, bitmap)
        }
    }

    private val nonBitmapIconResIds = ConcurrentHashMap.newKeySet<Int>()
    private val inFlightIconBinds = ConcurrentHashMap<String, CopyOnWriteArrayList<PendingIconBind>>()
    private val iconMainHandler = Handler(Looper.getMainLooper())
    private val iconDecodeExecutor = ThreadPoolExecutor(
        2,
        2,
        0L,
        TimeUnit.MILLISECONDS,
        LifoTaskQueue<Runnable>(),
        ThreadFactory { r ->
            Thread(r, "AliceHub-IconDecode").apply {
                isDaemon = true
                priority = Thread.NORM_PRIORITY - 1
            }
        }
    )

    private val iconDispatcher = iconDecodeExecutor.asCoroutineDispatcher()

    private fun builtInIconPadding(context: Context, desc: GameDescriptor): Int =
        if (desc.id == GameCatalog.ID_DOHNA_DOHNA) dpInt(context, 2) else 0

    private fun iconTargetPx(context: Context, frameWidth: Int, pad: Int): Int =
        normalizeBuiltInIconTargetPx((frameWidth - pad * 2).coerceAtLeast(dpInt(context, 48)))

    // Warm only bundled resources. No row references, disk probes for custom games,
    // or callbacks into views moving under the user's finger.
    fun prefetchBuiltInIcons(
        scope: CoroutineScope,
        context: Context,
        icons: List<GameDescriptor>
    ): Job {
        val app = context.applicationContext
        val width = context.resources.getDimensionPixelSize(R.dimen.launcher_icon_size)
        return scope.launch(iconDispatcher) {
            for (desc in icons) {
                if (!isActive) break
                if (!GameCatalog.isBuiltInGameId(desc.id)) continue
                val target = iconTargetPx(app, width, builtInIconPadding(app, desc))
                if (!inFlightIconBinds.containsKey("b:${desc.iconRes}:$target")) {
                    decodeCachedBuiltInIcon(app, desc.iconRes, target)
                }
            }
        }
    }

    private fun builtInIconCacheKey(resId: Int, clampedPx: Int): String = "$resId:$clampedPx"

    private fun getCachedBuiltInIcon(resId: Int, targetPx: Int): Bitmap? {
        val clampedPx = normalizeBuiltInIconTargetPx(targetPx)
        val cacheKey = builtInIconCacheKey(resId, clampedPx)
        return synchronized(builtInIconCache) {
            builtInIconCache.get(cacheKey)?.takeIf { !it.isRecycled }
        }
    }

    private fun isXmlDrawableResource(res: android.content.res.Resources, resId: Int): Boolean {
        return runCatching {
            val tv = TypedValue()
            res.getValue(resId, tv, true)
            tv.string?.toString()?.endsWith(".xml", ignoreCase = true) == true
        }.getOrDefault(false)
    }

    private fun decodeCachedBuiltInIcon(context: Context, resId: Int, targetPx: Int): Bitmap? {
        if (resId in nonBitmapIconResIds) return null
        val clampedPx = normalizeBuiltInIconTargetPx(targetPx)
        val cacheKey = builtInIconCacheKey(resId, clampedPx)
        synchronized(builtInIconCache) {
            builtInIconCache.get(cacheKey)?.takeIf { !it.isRecycled }
        }?.let { return it }

        return try {
            val res = context.resources
            if (isXmlDrawableResource(res, resId)) {
                nonBitmapIconResIds.add(resId)
                return null
            }
            val finalBitmap: Bitmap = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                // Single-pass hardware decode: GraphicBuffer-backed GPU texture (zero CPU copy,
                // zero RenderThread upload stalls) + MEMORY_POLICY_LOW_RAM uses RGB_565 for the
                // 167 opaque WebPs while preserving ARGB_8888 alpha for transparent artwork.
                val source = ImageDecoder.createSource(res, resId)
                fun decodeWithAllocator(allocator: Int): Bitmap =
                    ImageDecoder.decodeBitmap(source) { decoder, info, _ ->
                        decoder.allocator = allocator
                        decoder.memorySizePolicy = ImageDecoder.MEMORY_POLICY_LOW_RAM
                        val srcW = info.size.width
                        val srcH = info.size.height
                        val maxDim = maxOf(srcW, srcH)
                        if (maxDim > clampedPx && srcW > 0 && srcH > 0) {
                            val scale = clampedPx.toFloat() / maxDim.toFloat()
                            decoder.setTargetSize(
                                (srcW * scale).roundToInt().coerceAtLeast(1),
                                (srcH * scale).roundToInt().coerceAtLeast(1),
                            )
                        }
                    }
                try {
                    decodeWithAllocator(ImageDecoder.ALLOCATOR_HARDWARE)
                } catch (_: Throwable) {
                    decodeWithAllocator(ImageDecoder.ALLOCATOR_SOFTWARE)
                }
            } else {
                val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                BitmapFactory.decodeResource(res, resId, bounds)
                val srcW = bounds.outWidth
                val srcH = bounds.outHeight
                if (srcW <= 0 || srcH <= 0) {
                    nonBitmapIconResIds.add(resId)
                    return null
                }
                val opts = BitmapFactory.Options().apply {
                    inSampleSize = computeIconSampleSize(srcW, srcH, clampedPx)
                    // Opaque WebP decodes to RGB_565 (2 B/px); transparent WebP auto-upgrades to ARGB_8888.
                    inPreferredConfig = Bitmap.Config.RGB_565
                }
                val decoded = BitmapFactory.decodeResource(res, resId, opts) ?: return null
                val maxDim = maxOf(decoded.width, decoded.height)
                if (maxDim > clampedPx && decoded.width > 0 && decoded.height > 0) {
                    val scale = clampedPx.toFloat() / maxDim.toFloat()
                    val outW = (decoded.width * scale).roundToInt().coerceAtLeast(1)
                    val outH = (decoded.height * scale).roundToInt().coerceAtLeast(1)
                    val resized = Bitmap.createScaledBitmap(decoded, outW, outH, true)
                    if (resized !== decoded) decoded.recycle()
                    resized
                } else {
                    decoded
                }
            }

            synchronized(builtInIconCache) {
                builtInIconCache.put(cacheKey, finalBitmap)
            }
            finalBitmap
        } catch (_: Throwable) {
            null
        }
    }

    private fun ensureIconFrameState(frame: View, radius: Float, frameColor: Int): IconFrameState {
        val existing = frame.tag as? IconFrameState
        if (existing != null) {
            if (existing.radius != radius) {
                existing.radius = radius
                existing.placeholder.cornerRadius = radius
                frame.invalidateOutline()
            }
            return existing
        }
        val placeholder = GradientDrawable().apply {
            cornerRadius = radius
            setColor(frameColor)
        }
        val state = IconFrameState(radius = radius, placeholder = placeholder)
        frame.tag = state
        frame.outlineProvider = object : ViewOutlineProvider() {
            override fun getOutline(view: View, outline: Outline) {
                outline.setRoundRect(0, 0, view.width, view.height, state.radius)
            }
        }
        frame.clipToOutline = true
        return state
    }

    private fun updateIconFrameBackdrop(
        frame: View,
        state: IconFrameState,
        frameColor: Int,
        needsBackdrop: Boolean,
    ) {
        // Removing the background when an opaque decode completes requests layout all
        // the way up to the ListView. Keep the same drawable and only change its paint.
        val placeholder = state.placeholder
        if (!needsBackdrop && frame.background == null) return
        if (placeholder.color?.defaultColor != frameColor) placeholder.setColor(frameColor)
        placeholder.alpha = if (needsBackdrop) 255 else 0
        if (frame.background !== placeholder) frame.background = placeholder
    }

    internal fun iconNeedsFrameBackdrop(pad: Int, bitmap: Bitmap): Boolean =
        pad > 0 || bitmap.hasAlpha() || bitmap.width != bitmap.height

    /**
     * Shows a game's icon inside its rounded frame (game list and game hub).
     *
     * Returns true when the icon is already bound (or synchronously scheduled without deferral),
     * and false when [deferAsyncDecode] deferred an uncached decode during scrolling.
     */
    fun bindGameIcon(
        frame: View,
        iconView: ImageView,
        desc: GameDescriptor,
        item: Item?,
        radiusDp: Float,
        deferAsyncDecode: Boolean = false,
    ): Boolean {
        val ctx = frame.context
        ensureTrimMemoryRegistered(ctx)
        val radius = dp(ctx, radiusDp)
        val frameState = ensureIconFrameState(frame, radius, desc.iconFrameColor)

        val builtIn = GameCatalog.isBuiltInGameId(desc.id)
        val frameWidth = frame.layoutParams?.width?.takeIf { it > 0 } ?: dpInt(ctx, 56)
        val pad = if (builtIn) builtInIconPadding(ctx, desc) else frameWidth / 10
        if (frame.paddingLeft != pad || frame.paddingTop != pad ||
            frame.paddingRight != pad || frame.paddingBottom != pad
        ) {
            frame.setPadding(pad, pad, pad, pad)
        }

        val targetPx = iconTargetPx(ctx, frameWidth, pad)
        val bindKey = if (builtIn) {
            "b:${desc.iconRes}:$targetPx"
        } else {
            "c:${item?.icon?.absolutePath.orEmpty()}:${item?.cachedIconFingerprint.orEmpty()}:${desc.iconRes}:$targetPx"
        }
        val prevBindKey = iconView.tag
        iconView.tag = bindKey

        val cachedBitmap = if (builtIn) {
            getCachedBuiltInIcon(desc.iconRes, targetPx)
        } else {
            item?.getCachedIconBitmap(targetPx)
        }
        if (cachedBitmap != null) {
            updateIconFrameBackdrop(
                frame,
                frameState,
                desc.iconFrameColor,
                needsBackdrop = iconNeedsFrameBackdrop(pad, cachedBitmap),
            )
            iconView.setImageBitmap(cachedBitmap)
            return true
        }
        if (builtIn && desc.iconRes in nonBitmapIconResIds) {
            updateIconFrameBackdrop(frame, frameState, desc.iconFrameColor, needsBackdrop = true)
            iconView.setImageResource(desc.iconRes)
            return true
        }
        if (!builtIn && item?.icon == null) {
            updateIconFrameBackdrop(frame, frameState, desc.iconFrameColor, needsBackdrop = true)
            iconView.setImageResource(desc.iconRes)
            return true
        }

        // Clear any stale recycled bitmap so fast scrolling never flashes the wrong game's artwork.
        updateIconFrameBackdrop(frame, frameState, desc.iconFrameColor, needsBackdrop = true)
        if (prevBindKey != bindKey) {
            iconView.setImageDrawable(null)
        }
        if (deferAsyncDecode) {
            return false
        }

        val pending = PendingIconBind(
            frameRef = WeakReference(frame),
            iconRef = WeakReference(iconView),
            bindKey = bindKey,
            resId = desc.iconRes,
            pad = pad,
            frameColor = desc.iconFrameColor,
            radius = radius,
        )

        val myWaiters = CopyOnWriteArrayList<PendingIconBind>()
        var shouldSubmit = false
        inFlightIconBinds.compute(bindKey) { _, existing ->
            if (existing != null) {
                existing.add(pending)
                existing
            } else {
                shouldSubmit = true
                myWaiters.add(pending)
                myWaiters
            }
        }
        if (!shouldSubmit) {
            return true
        }

        val appCtx = ctx.applicationContext
        val resId = desc.iconRes
        iconDecodeExecutor.execute {
            try {
                // Atomically skip & remove if every waiting ImageView has already scrolled off screen.
                var aborted = false
                inFlightIconBinds.computeIfPresent(bindKey) { _, current ->
                    if (current !== myWaiters) {
                        current
                    } else if (current.none { it.iconRef.get()?.tag == bindKey }) {
                        aborted = true
                        null
                    } else {
                        current
                    }
                }
                if (aborted) return@execute

                val decoded = if (builtIn) {
                    decodeCachedBuiltInIcon(appCtx, resId, targetPx)
                } else {
                    item?.getIconBitmap(targetPx)
                }
                if (!inFlightIconBinds.remove(bindKey, myWaiters)) return@execute
                val stillActive = myWaiters.filter { it.iconRef.get()?.tag == bindKey }
                if (stillActive.isEmpty()) return@execute

                // Only call prepareToDraw() for software bitmaps that still have an on-screen waiter.
                if (decoded != null && !decoded.isRecycled && decoded.config != Bitmap.Config.HARDWARE) {
                    decoded.prepareToDraw()
                }
                iconMainHandler.post {
                    for (waiter in stillActive) {
                        val targetView = waiter.iconRef.get() ?: continue
                        if (targetView.tag != waiter.bindKey) continue
                        val targetFrame = waiter.frameRef.get()
                        if (decoded != null && !decoded.isRecycled) {
                            if (targetFrame != null) {
                                val st = ensureIconFrameState(targetFrame, waiter.radius, waiter.frameColor)
                                updateIconFrameBackdrop(
                                    targetFrame,
                                    st,
                                    waiter.frameColor,
                                    needsBackdrop = iconNeedsFrameBackdrop(waiter.pad, decoded),
                                )
                            }
                            targetView.setImageBitmap(decoded)
                        } else {
                            if (targetFrame != null) {
                                val st = ensureIconFrameState(targetFrame, waiter.radius, waiter.frameColor)
                                updateIconFrameBackdrop(targetFrame, st, waiter.frameColor, needsBackdrop = true)
                            }
                            targetView.setImageResource(waiter.resId)
                        }
                    }
                }
            } finally {
                inFlightIconBinds.remove(bindKey, myWaiters)
            }
        }
        return true
    }

    /** Icon centered in a softly tinted rounded square (leading icon of action rows). */
    fun tonalIcon(context: Context, iconRes: Int, color: Int): Drawable {
        val size = dpInt(context, 38)
        val iconSize = dpInt(context, 20)
        val night = isNight(context)
        val surface = surfaceColor(context)
        val fg = accentOnSurface(context, color)
        val opaqueColor = opaqueRgb(color)
        val plateColor = if (night) {
            withAlpha(fg, 0x30)
        } else if (opaqueColor != fg && contrastRatio(opaqueColor, surface) >= 1.25f) {
            withAlpha(blend(opaqueColor, fg, 0.20f), 0x26)
        } else {
            withAlpha(fg, 0x1F)
        }
        val plate = GradientDrawable().apply {
            cornerRadius = dp(context, 12f)
            setColor(plateColor)
            setSize(size, size)
        }
        val icon = context.getDrawable(iconRes)!!.mutate()
        icon.setTint(fg)
        return LayerDrawable(arrayOf(plate, icon)).apply {
            setLayerSize(1, iconSize, iconSize)
            setLayerGravity(1, Gravity.CENTER)
        }
    }

    /** Turns a button into a settings-like row: tinted icon at the start, chevron at the end. */
    fun styleActionRow(button: Button, iconRes: Int, accent: Int) {
        val ctx = button.context
        val chevron = ctx.getDrawable(R.drawable.ic_chevron_right)!!.mutate()
        chevron.setTint(ctx.getColor(R.color.ui_text_tertiary))
        button.setCompoundDrawablesRelativeWithIntrinsicBounds(
            tonalIcon(ctx, iconRes, accent), null, chevron, null
        )
    }

    /** Solid accent-colored button background with a contrast-aware ripple. */
    fun accentButtonBackground(context: Context, color: Int, radiusDp: Float): Drawable {
        val shape = GradientDrawable().apply {
            cornerRadius = dp(context, radiusDp)
            setColor(color)
        }
        val rippleColor = if (contrastOn(color) == Color.WHITE) {
            context.getColor(R.color.ui_ripple_on_color)
        } else {
            DARK_RIPPLE_ON_COLOR
        }
        return RippleDrawable(
            ColorStateList.valueOf(rippleColor), shape, null
        )
    }

    /**
     * Label with a leading icon that stays centered together with the text (a compound
     * drawable would stick to the button edge instead).
     */
    fun iconLabel(
        context: Context,
        iconRes: Int,
        tint: Int,
        label: CharSequence,
        iconDp: Int = 22,
        gapDp: Int = 6
    ): CharSequence {
        val size = dpInt(context, iconDp)
        val icon = context.getDrawable(iconRes)!!.mutate()
        icon.setTint(tint)
        icon.setBounds(0, 0, size, size)
        return SpannableStringBuilder()
            .append(" ", CenteredIconSpan(icon, dpInt(context, gapDp)), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE)
            .append(label)
    }

    /** Wraps a dialog content view (e.g. an EditText) so it lines up with the dialog title. */
    fun dialogContent(context: Context, child: View): View =
        FrameLayout(context).apply {
            setPadding(dpInt(context, 20), dpInt(context, 8), dpInt(context, 20), 0)
            addView(
                child,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                )
            )
        }

    /**
     * Material You tri-tone circular palette swatch: top half = primary, bottom-left = tonal
     * container, bottom-right = neutral surface tint, with an outer ring and centered check badge
     * when selected.
     */
    fun paletteSwatchDrawable(
        context: Context,
        primary: Int,
        onPrimary: Int,
        tonalBg: Int,
        canvasBg: Int,
        selected: Boolean
    ): Drawable = object : Drawable() {
        private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
        private val checkPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
        }
        private val outlineColor = context.getColor(R.color.ui_outline)
        private val ringWidth = dp(context, 2.2f)
        private val ringGap = dp(context, 2.5f)
        private val outlineWidth = dp(context, 1f).coerceAtLeast(1f)
        private val arcRect = RectF()
        private val checkPath = Path()

        override fun draw(canvas: Canvas) {
            val b = bounds
            val cx = b.exactCenterX()
            val cy = b.exactCenterY()
            val outerR = minOf(b.width(), b.height()) / 2f
            val innerR = (outerR - ringWidth - ringGap).coerceAtLeast(1f)

            if (selected) {
                strokePaint.color = primary
                strokePaint.strokeWidth = ringWidth
                canvas.drawCircle(cx, cy, outerR - ringWidth / 2f, strokePaint)
            }

            arcRect.set(cx - innerR, cy - innerR, cx + innerR, cy + innerR)

            // Top semicircle: primary color
            fillPaint.color = primary
            canvas.drawArc(arcRect, 180f, 180f, true, fillPaint)

            // Bottom-left quarter: tonal container
            fillPaint.color = tonalBg
            canvas.drawArc(arcRect, 90f, 90f, true, fillPaint)

            // Bottom-right quarter: page canvas tint
            fillPaint.color = canvasBg
            canvas.drawArc(arcRect, 0f, 90f, true, fillPaint)

            // Crisp hairline outline around the color disc
            strokePaint.color = outlineColor
            strokePaint.strokeWidth = outlineWidth
            canvas.drawCircle(cx, cy, innerR - outlineWidth / 2f, strokePaint)

            if (selected) {
                val badgeR = innerR * 0.44f
                fillPaint.color = primary
                canvas.drawCircle(cx, cy, badgeR, fillPaint)

                checkPaint.color = onPrimary
                checkPaint.strokeWidth = dp(context, 1.9f)
                checkPath.reset()
                checkPath.moveTo(cx - badgeR * 0.46f, cy + badgeR * 0.04f)
                checkPath.lineTo(cx - badgeR * 0.12f, cy + badgeR * 0.36f)
                checkPath.lineTo(cx + badgeR * 0.48f, cy - badgeR * 0.32f)
                canvas.drawPath(checkPath, checkPaint)
            }
        }

        override fun setAlpha(alpha: Int) {
            fillPaint.alpha = alpha
            strokePaint.alpha = alpha
            checkPaint.alpha = alpha
        }

        override fun setColorFilter(colorFilter: ColorFilter?) {
            fillPaint.colorFilter = colorFilter
            strokePaint.colorFilter = colorFilter
            checkPaint.colorFilter = colorFilter
        }

        @Deprecated("Deprecated in Java")
        override fun getOpacity(): Int = PixelFormat.TRANSLUCENT
    }

    /** Centered icon stacked above a single concise empty-state label. */
    fun bindEmptyState(view: TextView, iconRes: Int, text: CharSequence) {
        val ctx = view.context
        val size = dpInt(ctx, 36)
        val icon = ctx.getDrawable(iconRes)!!.mutate()
        icon.setTint(ctx.getColor(R.color.ui_text_tertiary))
        icon.setBounds(0, 0, size, size)
        view.setCompoundDrawables(null, icon, null, null)
        view.compoundDrawablePadding = dpInt(ctx, 10)
        view.gravity = Gravity.CENTER
        view.text = text
    }

    /** Draws an icon vertically centered on the text without changing the line height. */
    private class CenteredIconSpan(
        private val icon: Drawable,
        private val gapPx: Int
    ) : ReplacementSpan() {
        override fun getSize(
            paint: Paint,
            text: CharSequence?,
            start: Int,
            end: Int,
            fm: Paint.FontMetricsInt?
        ): Int = icon.bounds.width() + gapPx

        override fun draw(
            canvas: Canvas,
            text: CharSequence?,
            start: Int,
            end: Int,
            x: Float,
            top: Int,
            y: Int,
            bottom: Int,
            paint: Paint
        ) {
            val metrics = paint.fontMetricsInt
            val centerY = y + (metrics.ascent + metrics.descent) / 2f
            canvas.save()
            canvas.translate(x, centerY - icon.bounds.height() / 2f)
            icon.draw(canvas)
            canvas.restore()
        }
    }
}
