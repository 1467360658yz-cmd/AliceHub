package io.github.kichikuou.xsystem4

import android.content.Context

enum class GameUpscaling(val key: String, val labelRes: Int) {
    DEFAULT("default", R.string.hub_upscaling_default),
    ANIME4K("anime4k", R.string.hub_upscaling_anime4k),
    LANCZOS("lanczos", R.string.hub_upscaling_lanczos),
    NEAREST("nearest", R.string.hub_upscaling_nearest);

    companion object {
        private const val PREFS_NAME = "alicehub_settings"
        private const val KEY_PREFIX = "hub_game_upscaling_"

        fun fromKey(key: String?): GameUpscaling = values().firstOrNull { it.key == key } ?: DEFAULT

        private fun prefs(context: Context) =
            context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

        fun get(context: Context, instanceKey: String): GameUpscaling =
            fromKey(prefs(context).getString(KEY_PREFIX + instanceKey, null))

        fun set(context: Context, instanceKey: String, mode: GameUpscaling) {
            val editor = prefs(context).edit()
            val key = KEY_PREFIX + instanceKey
            if (mode == DEFAULT) {
                editor.remove(key)
            } else {
                editor.putString(key, mode.key)
            }
            editor.apply()
        }
    }
}
