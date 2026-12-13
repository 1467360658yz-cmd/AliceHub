package io.github.kichikuou.xsystem4

import android.os.SystemClock
import android.view.View
import android.view.Window
import android.widget.AbsListView

/** A temporary window hint for launcher scrolling, independent of the game's FPS cap. */
internal class ScrollRefreshRate(private val window: Window) :
    AbsListView.OnScrollListener, View.OnScrollChangeListener, Runnable {

    private var requestedHz = 0f
    private var idleAt = 0L

    private fun start(view: View) {
        if (requestedHz != 0f) return
        val attrs = window.attributes
        if (attrs.preferredDisplayModeId != 0 || attrs.preferredRefreshRate != 0f) return
        val display = view.display ?: return
        val current = display.mode
        var peak = 0f
        for (mode in display.supportedModes) {
            if (mode.physicalWidth == current.physicalWidth &&
                mode.physicalHeight == current.physicalHeight && mode.refreshRate > peak
            ) peak = mode.refreshRate
        }
        if (peak < 61f) return
        requestedHz = peak
        attrs.preferredRefreshRate = peak
        window.attributes = attrs
    }

    fun stop() {
        if (idleAt != 0L) {
            window.decorView.removeCallbacks(this)
            idleAt = 0L
        }
        if (requestedHz == 0f) return
        val attrs = window.attributes
        if (attrs.preferredRefreshRate == requestedHz) {
            attrs.preferredRefreshRate = 0f
            window.attributes = attrs
        }
        requestedHz = 0f
    }

    override fun onScrollStateChanged(view: AbsListView, state: Int) {
        if (state == AbsListView.OnScrollListener.SCROLL_STATE_IDLE) stop() else start(view)
    }

    override fun onScroll(view: AbsListView, first: Int, visible: Int, total: Int) = Unit

    // ScrollView has no idle callback. Only schedule once per burst, including flings.
    override fun onScrollChange(view: View, x: Int, y: Int, oldX: Int, oldY: Int) {
        if (y == oldY) return
        val idleDelay = 250L
        if (idleAt == 0L) {
            start(view)
            window.decorView.postDelayed(this, idleDelay)
        }
        idleAt = SystemClock.uptimeMillis() + idleDelay
    }

    override fun run() {
        val remaining = idleAt - SystemClock.uptimeMillis()
        if (remaining > 0L) window.decorView.postDelayed(this, remaining) else stop()
    }
}
