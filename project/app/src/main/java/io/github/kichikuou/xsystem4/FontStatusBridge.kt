package io.github.kichikuou.xsystem4

/**
 * Font load state reported by the running engine (xsystem4 or xsystem35).
 *
 * The game process loads the font lazily while starting up, so the UI polls this until
 * the state is [STATUS_LOADED] or [STATUS_FALLBACK] and then tells the player which
 * font is actually in use.
 */
internal object FontStatusBridge {
    /** No custom font was requested for this launch. */
    const val STATUS_NONE = 0

    /** A custom font was requested but the engine has not loaded its fonts yet. */
    const val STATUS_PENDING = 1

    /** The custom font was loaded successfully. */
    const val STATUS_LOADED = 2

    /** The custom font could not be opened; the engine uses its built-in font. */
    const val STATUS_FALLBACK = 3

    @JvmStatic
    external fun nativeGetFontStatus(): Int

    fun query(): Int = try {
        nativeGetFontStatus()
    } catch (_: Throwable) {
        STATUS_NONE
    }
}
