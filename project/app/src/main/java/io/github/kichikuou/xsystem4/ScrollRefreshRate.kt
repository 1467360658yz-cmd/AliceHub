package io.github.kichikuou.xsystem4

import android.os.SystemClock
import android.view.View
import android.view.Window
import android.widget.AbsListView

/** A temporary window hint for launcher scrolling, independent of the game's FPS cap. */
internal class ScrollRefreshRate(private val window: Window) :
    AbsListView.OnScrollListener, View.OnScrollChangeListener, Runnable {

    private var requestedHz = 0f
    private var requestedMode = 0
    private var idleAt = 0L
    private var listMoving = false
    var active = true
        set(value) {
            field = value
            if (!value) stop()
        }

    private fun start(view: View) {
        if (requestedHz != 0f) return
        val attrs = window.attributes
        if (attrs.preferredDisplayModeId != 0 || attrs.preferredRefreshRate != 0f) return
        val display = view.display ?: return
        val current = display.mode
        var peak = current
        for (mode in display.supportedModes) {
            if (mode.physicalWidth == current.physicalWidth &&
                mode.physicalHeight == current.physicalHeight && mode.refreshRate > peak.refreshRate
            ) peak = mode
        }
        if (peak.refreshRate < 61f) return
        // Some devices ignore the rate hint alone. Never request a resolution change.
        requestedMode = peak.modeId
        requestedHz = peak.refreshRate
        attrs.preferredDisplayModeId = requestedMode
        attrs.preferredRefreshRate = requestedHz
        window.attributes = attrs
    }

    fun stop() {
        listMoving = false
        if (idleAt != 0L) {
            window.decorView.removeCallbacks(this)
            idleAt = 0L
        }
        if (requestedHz == 0f) return
        val attrs = window.attributes
        if (attrs.preferredDisplayModeId == requestedMode) attrs.preferredDisplayModeId = 0
        if (attrs.preferredRefreshRate == requestedHz) attrs.preferredRefreshRate = 0f
        window.attributes = attrs
        requestedMode = 0
        requestedHz = 0f
    }

    // Warm up before the first scroll frame, including touches consumed by children.
    fun onTouchDown() {
        if (active && !listMoving) extend(window.decorView)
    }

    override fun onScrollStateChanged(view: AbsListView, state: Int) {
        if (!active) return
        listMoving = state != AbsListView.OnScrollListener.SCROLL_STATE_IDLE
        if (listMoving) start(view) else if (requestedHz != 0f) extend(view)
    }

    override fun onScroll(view: AbsListView, first: Int, visible: Int, total: Int) = Unit

    override fun onScrollChange(view: View, x: Int, y: Int, oldX: Int, oldY: Int) {
        if (active && y != oldY) extend(view)
    }

    // One callback per burst, even on 120 Hz displays. Bridge short pauses between swipes.
    private fun extend(view: View) {
        val delay = 600L
        if (idleAt == 0L) {
            start(view)
            window.decorView.postDelayed(this, delay)
        }
        idleAt = SystemClock.uptimeMillis() + delay
    }

    override fun run() {
        if (listMoving) {
            idleAt = 0L // The final IDLE notification will schedule the release.
            return
        }
        val remaining = idleAt - SystemClock.uptimeMillis()
        if (remaining > 0L) window.decorView.postDelayed(this, remaining) else stop()
    }
}
