package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.Dialog
import android.content.Context
import android.hardware.display.DisplayManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.view.Display
import android.view.Window

/**
 * Requests high refresh rate (targeting 120 Hz at the current physical resolution)
 * continuously for all UI activities and dialogs, independent of the game's FPS cap.
 */
internal object HighRefreshRate {
    const val TARGET_REFRESH_HZ = 120f
    private const val MIN_HIGH_REFRESH_HZ = 60.5f
    private const val TARGET_TOLERANCE_HZ = 0.5f

    /**
     * Selects the best high-refresh [Display.Mode] at the display's current physical resolution:
     * - Never changes physical width/height.
     * - Prefers the lowest mode covering [targetHz] (119.88 Hz counts as 120 Hz, and 120 Hz is
     *   preferred over 144 Hz when both exist at the same resolution).
     * - Falls back to the highest mode above 60 Hz (e.g. 90 Hz, or 144 Hz if no 120 Hz mode exists).
     * - Returns null on 60 Hz-only displays.
     */
    fun selectMode(display: Display, targetHz: Float = TARGET_REFRESH_HZ): Display.Mode? {
        val current = try {
            display.mode
        } catch (_: Throwable) {
            return null
        } ?: return null
        val modes = try {
            display.supportedModes
        } catch (_: Throwable) {
            return null
        } ?: return null

        var matching: Display.Mode? = null
        var fastest: Display.Mode? = null
        for (mode in modes) {
            val hz = mode.refreshRate
            if (hz <= MIN_HIGH_REFRESH_HZ ||
                mode.physicalWidth != current.physicalWidth ||
                mode.physicalHeight != current.physicalHeight
            ) {
                continue
            }
            if (hz >= targetHz - TARGET_TOLERANCE_HZ &&
                (matching == null || hz < matching.refreshRate)
            ) {
                matching = mode
            }
            if (fastest == null || hz > fastest.refreshRate) {
                fastest = mode
            }
        }
        return matching ?: fastest
    }

    fun resolveDisplay(window: Window, context: Context? = null): Display? {
        try {
            window.peekDecorView()?.display?.let { return it }
        } catch (_: Throwable) {
        }
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                (context ?: window.context).display?.let { return it }
            } catch (_: Throwable) {
            }
        }
        return try {
            @Suppress("DEPRECATION")
            window.windowManager?.defaultDisplay
        } catch (_: Throwable) {
            null
        }
    }

    /**
     * Applies the 120 Hz high-refresh hint to a standalone window (e.g. a Dialog),
     * respecting any explicit non-zero preference already set on that window.
     */
    fun apply(window: Window?, context: Context? = null): Boolean {
        if (window == null) return false
        val display = resolveDisplay(window, context) ?: return false
        val selected = selectMode(display) ?: return false
        val attrs = window.attributes ?: return false
        if (attrs.preferredDisplayModeId != 0 && attrs.preferredDisplayModeId != selected.modeId) {
            return false
        }
        if (attrs.preferredDisplayModeId == 0 &&
            attrs.preferredRefreshRate != 0f &&
            attrs.preferredRefreshRate != selected.refreshRate
        ) {
            return false
        }
        if (attrs.preferredDisplayModeId == selected.modeId &&
            attrs.preferredRefreshRate == selected.refreshRate
        ) {
            return true
        }
        attrs.preferredDisplayModeId = selected.modeId
        attrs.preferredRefreshRate = selected.refreshRate
        window.attributes = attrs
        return true
    }

    fun apply(dialog: Dialog?): Boolean {
        if (dialog == null) return false
        return apply(dialog.window, dialog.context)
    }

    /**
     * Keeps an Activity window continuously requesting high refresh rate across lifecycle
     * transitions, focus changes, configuration changes, and runtime display switches.
     */
    class WindowController(private val activity: Activity) : DisplayManager.DisplayListener {
        private var appliedModeId = 0
        private var appliedHz = 0f
        private var listening = false
        private val handler = Handler(Looper.getMainLooper())

        fun apply() {
            if (activity.isFinishing || activity.isDestroyed) return
            val window = activity.window ?: return
            val display = resolveDisplay(window, activity) ?: return
            val attrs = window.attributes ?: return

            val ownsCurrent =
                (attrs.preferredDisplayModeId == 0 || attrs.preferredDisplayModeId == appliedModeId) &&
                    (attrs.preferredRefreshRate == 0f || attrs.preferredRefreshRate == appliedHz)
            if (!ownsCurrent) return

            val selected = selectMode(display)
            val targetModeId = selected?.modeId ?: 0
            val targetHz = selected?.refreshRate ?: 0f
            if (attrs.preferredDisplayModeId != targetModeId || attrs.preferredRefreshRate != targetHz) {
                attrs.preferredDisplayModeId = targetModeId
                attrs.preferredRefreshRate = targetHz
                window.attributes = attrs
            }
            appliedModeId = targetModeId
            appliedHz = targetHz
        }

        fun startListening() {
            apply()
            if (listening) return
            try {
                val dm = activity.getSystemService(Context.DISPLAY_SERVICE) as? DisplayManager ?: return
                dm.registerDisplayListener(this, handler)
                listening = true
            } catch (_: Throwable) {
            }
        }

        fun stopListening() {
            if (!listening) return
            listening = false
            try {
                val dm = activity.getSystemService(Context.DISPLAY_SERVICE) as? DisplayManager ?: return
                dm.unregisterDisplayListener(this)
            } catch (_: Throwable) {
            }
        }

        override fun onDisplayAdded(displayId: Int) = Unit

        override fun onDisplayRemoved(displayId: Int) = Unit

        override fun onDisplayChanged(displayId: Int) {
            val window = activity.window ?: return
            val activeDisplay = resolveDisplay(window, activity)
            if (activeDisplay == null || activeDisplay.displayId == displayId) {
                apply()
            }
        }
    }
}
