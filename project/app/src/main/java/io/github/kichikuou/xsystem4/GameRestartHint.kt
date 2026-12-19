package io.github.kichikuou.xsystem4

import android.content.Context
import android.widget.Toast

/** Toast helper for settings that the running game only reads again on its next launch. */
internal object GameRestartHint {
    fun show(context: Context) {
        Toast.makeText(context, R.string.game_restart_required_toast, Toast.LENGTH_LONG).show()
    }

    /** True when any game process is running and the toast was shown. */
    fun showIfGameRunning(context: Context): Boolean {
        if (!GameCatalog.getRunningGameState(context).running) return false
        show(context)
        return true
    }

    /** Only warn for the game whose launch-time settings were edited, not for another running game. */
    fun showIfSameGameRunning(context: Context, gameRoot: String): Boolean {
        val state = GameCatalog.getRunningGameState(context)
        if (!state.running || state.root != gameRoot) return false
        show(context)
        return true
    }
}
