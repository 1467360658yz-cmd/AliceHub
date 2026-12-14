package io.github.kichikuou.xsystem4

import android.content.Context
import java.io.File
import java.util.Locale

enum class GameUpscaling(
    val key: String,
    val labelRes: Int,
    val descRes: Int,
    val badgeRes: Int,
    val supportsStrength: Boolean,
    val defaultStrength: Int,
    val supportsDeblur: Boolean,
    val supportsAntiRinging: Boolean,
    val defaultMinScalePercent: Int
) {
    DEFAULT(
        key = "default",
        labelRes = R.string.hub_upscaling_default,
        descRes = R.string.upscaling_mode_default_desc,
        badgeRes = R.string.upscaling_badge_native,
        supportsStrength = false,
        defaultStrength = 0,
        supportsDeblur = false,
        supportsAntiRinging = false,
        defaultMinScalePercent = 100
    ),
    ANIME4K(
        key = "anime4k",
        labelRes = R.string.hub_upscaling_anime4k,
        descRes = R.string.upscaling_mode_anime4k_desc,
        badgeRes = R.string.upscaling_badge_anime,
        supportsStrength = true,
        defaultStrength = 80,
        supportsDeblur = true,
        supportsAntiRinging = true,
        defaultMinScalePercent = 120
    ),
    CAS(
        key = "cas",
        labelRes = R.string.hub_upscaling_cas,
        descRes = R.string.upscaling_mode_cas_desc,
        badgeRes = R.string.upscaling_badge_sharp,
        supportsStrength = true,
        defaultStrength = 75,
        supportsDeblur = false,
        supportsAntiRinging = false,
        defaultMinScalePercent = 100
    ),
    LANCZOS(
        key = "lanczos",
        labelRes = R.string.hub_upscaling_lanczos,
        descRes = R.string.upscaling_mode_lanczos_desc,
        badgeRes = R.string.upscaling_badge_smooth,
        supportsStrength = true,
        defaultStrength = 0,
        supportsDeblur = false,
        supportsAntiRinging = true,
        defaultMinScalePercent = 100
    ),
    NEAREST(
        key = "nearest",
        labelRes = R.string.hub_upscaling_nearest,
        descRes = R.string.upscaling_mode_nearest_desc,
        badgeRes = R.string.upscaling_badge_pixel,
        supportsStrength = false,
        defaultStrength = 0,
        supportsDeblur = false,
        supportsAntiRinging = false,
        defaultMinScalePercent = 100
    );

    companion object {
        private const val PREFS_NAME = "alicehub_settings"
        private const val KEY_PREFIX = "hub_game_upscaling_"

        const val ENV_MODE = "ALICEHUB_UPSCALER"
        const val ENV_STRENGTH = "ALICEHUB_UPSCALER_STRENGTH"
        const val ENV_DEBLUR = "ALICEHUB_UPSCALER_DEBLUR"
        const val ENV_ANTI_RING = "ALICEHUB_UPSCALER_ANTI_RING"
        const val ENV_MIN_SCALE = "ALICEHUB_UPSCALER_MIN_SCALE"

        const val STRENGTH_MIN = 0
        const val STRENGTH_MAX = 200
        const val DEBLUR_MIN = 0
        const val DEBLUR_MAX = 100
        const val MIN_SCALE_MIN = 100
        const val MIN_SCALE_MAX = 200

        @JvmStatic
        fun fromKey(key: String?): GameUpscaling {
            val token = key?.trim()?.substringBefore(';')?.lowercase(Locale.ROOT)
            return values().firstOrNull { it.key == token } ?: DEFAULT
        }

        private fun prefs(context: Context) =
            context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

        /**
         * Resolves a collision-free per-installation storage key for [gameDir].
         *
         * Managed installs in different private storage roots (e.g. app-private external vs
         * internal `games/`) share the same folder basename; include a canonical-path hash so
         * their upscaling configurations stay isolated. Linked/external installs already get
         * unique keys from [LinkedGameStorage.resolveSaveDirBaseName].
         */
        @JvmStatic
        @JvmOverloads
        fun resolveInstanceKey(
            context: Context,
            gameDir: File,
            managedRoots: List<File> = AppStorage.gameScanRoots(context)
        ): String {
            if (LinkedGameStorage.isInsideManagedRoots(context, gameDir, managedRoots)) {
                val norm = LinkedGameStorage.normalizePath(gameDir)
                val hash = LinkedGameStorage.shortPathHash(norm)
                return "managed_${hash}_${gameDir.name}"
            }
            return LinkedGameStorage.resolveSaveDirBaseName(context, gameDir, managedRoots)
        }

        private fun hasOtherManagedSameName(
            gameDir: File,
            managedRoots: List<File>
        ): Boolean {
            val selfNorm = LinkedGameStorage.normalizePath(gameDir)
            val targetName = gameDir.name
            for (root in managedRoots) {
                val sibling = File(root, targetName)
                if (sibling.isDirectory && LinkedGameStorage.normalizePath(sibling) != selfNorm) {
                    return true
                }
            }
            return false
        }

        @JvmStatic
        fun get(context: Context, instanceKey: String): GameUpscaling =
            getConfig(context, instanceKey).mode

        @JvmStatic
        fun set(context: Context, instanceKey: String, mode: GameUpscaling) {
            setConfig(context, instanceKey, GameUpscalingConfig.forMode(mode))
        }

        @JvmStatic
        fun getConfig(context: Context, instanceKey: String): GameUpscalingConfig =
            GameUpscalingConfig.parse(prefs(context).getString(KEY_PREFIX + instanceKey, null))

        @JvmStatic
        fun setConfig(context: Context, instanceKey: String, config: GameUpscalingConfig) {
            val normalized = config.normalized()
            val editor = prefs(context).edit()
            val key = KEY_PREFIX + instanceKey
            if (normalized.mode == DEFAULT) {
                editor.remove(key)
            } else {
                editor.putString(key, normalized.serialize())
            }
            editor.apply()
        }

        @JvmStatic
        @JvmOverloads
        fun getConfig(
            context: Context,
            gameDir: File,
            managedRoots: List<File> = AppStorage.gameScanRoots(context)
        ): GameUpscalingConfig {
            val sp = prefs(context)
            val resolvedKey = KEY_PREFIX + resolveInstanceKey(context, gameDir, managedRoots)
            if (sp.contains(resolvedKey)) {
                return GameUpscalingConfig.parse(sp.getString(resolvedKey, null))
            }
            if (LinkedGameStorage.isInsideManagedRoots(context, gameDir, managedRoots)) {
                val legacyKey = KEY_PREFIX + gameDir.name
                if (sp.contains(legacyKey)) {
                    return GameUpscalingConfig.parse(sp.getString(legacyKey, null))
                }
            }
            return GameUpscalingConfig.DEFAULT
        }

        @JvmStatic
        @JvmOverloads
        fun setConfig(
            context: Context,
            gameDir: File,
            config: GameUpscalingConfig,
            managedRoots: List<File> = AppStorage.gameScanRoots(context)
        ) {
            val normalized = config.normalized()
            val sp = prefs(context)
            val editor = sp.edit()
            val resolvedKey = KEY_PREFIX + resolveInstanceKey(context, gameDir, managedRoots)
            val isManaged = LinkedGameStorage.isInsideManagedRoots(context, gameDir, managedRoots)
            val legacyKey = if (isManaged) KEY_PREFIX + gameDir.name else null
            val hasLegacy = legacyKey != null && sp.contains(legacyKey)

            if (normalized.mode == DEFAULT) {
                if (hasLegacy && hasOtherManagedSameName(gameDir, managedRoots)) {
                    // Preserve another managed copy's legacy setting while explicitly overriding ours.
                    editor.putString(resolvedKey, DEFAULT.key)
                } else {
                    editor.remove(resolvedKey)
                    if (legacyKey != null && !hasOtherManagedSameName(gameDir, managedRoots)) {
                        editor.remove(legacyKey)
                    }
                }
            } else {
                editor.putString(resolvedKey, normalized.serialize())
                if (legacyKey != null && !hasOtherManagedSameName(gameDir, managedRoots)) {
                    editor.remove(legacyKey)
                }
            }
            editor.apply()
        }

        @JvmStatic
        @JvmOverloads
        fun clear(
            context: Context,
            gameDir: File,
            managedRoots: List<File> = AppStorage.gameScanRoots(context)
        ) {
            val sp = prefs(context)
            val editor = sp.edit()
            editor.remove(KEY_PREFIX + resolveInstanceKey(context, gameDir, managedRoots))
            if (LinkedGameStorage.isInsideManagedRoots(context, gameDir, managedRoots) &&
                !hasOtherManagedSameName(gameDir, managedRoots)
            ) {
                editor.remove(KEY_PREFIX + gameDir.name)
            }
            editor.apply()
        }
    }
}

data class GameUpscalingConfig(
    val mode: GameUpscaling = GameUpscaling.DEFAULT,
    val strength: Int = mode.defaultStrength,
    val deblur: Int = 0,
    val antiRinging: Boolean = mode.supportsAntiRinging,
    val minScalePercent: Int = mode.defaultMinScalePercent
) {
    fun normalized(): GameUpscalingConfig {
        if (mode == GameUpscaling.DEFAULT) return DEFAULT
        return GameUpscalingConfig(
            mode = mode,
            strength = if (mode.supportsStrength) {
                strength.coerceIn(GameUpscaling.STRENGTH_MIN, GameUpscaling.STRENGTH_MAX)
            } else {
                0
            },
            deblur = if (mode.supportsDeblur) {
                deblur.coerceIn(GameUpscaling.DEBLUR_MIN, GameUpscaling.DEBLUR_MAX)
            } else {
                0
            },
            antiRinging = if (mode.supportsAntiRinging) antiRinging else false,
            minScalePercent = minScalePercent.coerceIn(GameUpscaling.MIN_SCALE_MIN, GameUpscaling.MIN_SCALE_MAX)
        )
    }

    fun isModeDefaults(): Boolean {
        val n = normalized()
        return n == forMode(n.mode)
    }

    fun serialize(): String {
        val n = normalized()
        if (n.mode == GameUpscaling.DEFAULT) return GameUpscaling.DEFAULT.key
        if (n.isModeDefaults()) return n.mode.key
        val sb = StringBuilder(n.mode.key)
        if (n.mode.supportsStrength) {
            sb.append(";strength=").append(n.strength)
        }
        if (n.mode.supportsDeblur) {
            sb.append(";deblur=").append(n.deblur)
        }
        if (n.mode.supportsAntiRinging) {
            sb.append(";ar=").append(if (n.antiRinging) 1 else 0)
        }
        sb.append(";min=").append(n.minScalePercent)
        return sb.toString()
    }

    fun toEnvironmentMap(): Map<String, String> {
        val n = normalized()
        if (n.mode == GameUpscaling.DEFAULT) {
            return linkedMapOf(
                GameUpscaling.ENV_MODE to GameUpscaling.DEFAULT.key,
                GameUpscaling.ENV_STRENGTH to "",
                GameUpscaling.ENV_DEBLUR to "",
                GameUpscaling.ENV_ANTI_RING to "",
                GameUpscaling.ENV_MIN_SCALE to ""
            )
        }
        return linkedMapOf(
            GameUpscaling.ENV_MODE to n.mode.key,
            GameUpscaling.ENV_STRENGTH to if (n.mode.supportsStrength) n.strength.toString() else "",
            GameUpscaling.ENV_DEBLUR to if (n.mode.supportsDeblur) n.deblur.toString() else "",
            GameUpscaling.ENV_ANTI_RING to if (n.mode.supportsAntiRinging) {
                if (n.antiRinging) "1" else "0"
            } else {
                ""
            },
            GameUpscaling.ENV_MIN_SCALE to n.minScalePercent.toString()
        )
    }

    fun matchingPreset(): GameUpscalingPreset? {
        val n = normalized()
        return GameUpscalingPreset.values().firstOrNull { it.config.normalized() == n }
    }

    fun shortStatus(context: Context): String {
        val n = normalized()
        val modeLabel = context.getString(n.mode.labelRes)
        return when (n.mode) {
            GameUpscaling.DEFAULT, GameUpscaling.NEAREST -> modeLabel
            GameUpscaling.ANIME4K -> {
                if (n.deblur > 0) {
                    "$modeLabel ${n.strength}% · +${n.deblur}%"
                } else {
                    "$modeLabel ${n.strength}%"
                }
            }
            GameUpscaling.CAS -> "$modeLabel ${n.strength}%"
            GameUpscaling.LANCZOS -> {
                if (n.strength > 0) "$modeLabel +${n.strength}%" else modeLabel
            }
        }
    }

    companion object {
        @JvmField
        val DEFAULT = GameUpscalingConfig(
            mode = GameUpscaling.DEFAULT,
            strength = 0,
            deblur = 0,
            antiRinging = false,
            minScalePercent = 100
        )

        @JvmStatic
        fun forMode(mode: GameUpscaling): GameUpscalingConfig =
            if (mode == GameUpscaling.DEFAULT) {
                DEFAULT
            } else {
                GameUpscalingConfig(
                    mode = mode,
                    strength = mode.defaultStrength,
                    deblur = 0,
                    antiRinging = mode.supportsAntiRinging,
                    minScalePercent = mode.defaultMinScalePercent
                )
            }

        @JvmStatic
        fun parse(raw: String?): GameUpscalingConfig {
            if (raw.isNullOrBlank()) return DEFAULT
            val parts = raw.trim().split(';')
            val mode = GameUpscaling.fromKey(parts.firstOrNull())
            if (mode == GameUpscaling.DEFAULT) return DEFAULT
            var cfg = forMode(mode)
            for (i in 1 until parts.size) {
                val entry = parts[i].trim()
                val eq = entry.indexOf('=')
                if (eq <= 0 || eq >= entry.length - 1) continue
                val k = entry.substring(0, eq).trim().lowercase(Locale.ROOT)
                val v = entry.substring(eq + 1).trim()
                when (k) {
                    "strength" -> v.toIntOrNull()?.let { cfg = cfg.copy(strength = it) }
                    "deblur" -> v.toIntOrNull()?.let { cfg = cfg.copy(deblur = it) }
                    "ar", "antiring", "anti_ring" -> {
                        val on = v == "1" || v.equals("true", ignoreCase = true)
                        val off = v == "0" || v.equals("false", ignoreCase = true)
                        if (on || off) cfg = cfg.copy(antiRinging = on)
                    }
                    "min", "minscale", "min_scale" -> v.toIntOrNull()?.let { cfg = cfg.copy(minScalePercent = it) }
                }
            }
            return cfg.normalized()
        }
    }
}

enum class GameUpscalingPreset(
    val id: String,
    val labelRes: Int,
    val config: GameUpscalingConfig
) {
    ORIGINAL(
        id = "original",
        labelRes = R.string.upscaling_preset_original,
        config = GameUpscalingConfig.DEFAULT
    ),
    ANIME_BALANCED(
        id = "anime_balanced",
        labelRes = R.string.upscaling_preset_anime_balanced,
        config = GameUpscalingConfig(
            mode = GameUpscaling.ANIME4K,
            strength = 80,
            deblur = 0,
            antiRinging = true,
            minScalePercent = 120
        )
    ),
    ANIME_CRISP(
        id = "anime_crisp",
        labelRes = R.string.upscaling_preset_anime_crisp,
        config = GameUpscalingConfig(
            mode = GameUpscaling.ANIME4K,
            strength = 130,
            deblur = 50,
            antiRinging = true,
            minScalePercent = 110
        )
    ),
    SHARP_TEXT(
        id = "sharp_text",
        labelRes = R.string.upscaling_preset_sharp_text,
        config = GameUpscalingConfig(
            mode = GameUpscaling.CAS,
            strength = 85,
            deblur = 0,
            antiRinging = false,
            minScalePercent = 100
        )
    ),
    HD_SMOOTH(
        id = "hd_smooth",
        labelRes = R.string.upscaling_preset_hd_smooth,
        config = GameUpscalingConfig(
            mode = GameUpscaling.LANCZOS,
            strength = 20,
            deblur = 0,
            antiRinging = true,
            minScalePercent = 100
        )
    ),
    RETRO_PIXEL(
        id = "retro_pixel",
        labelRes = R.string.upscaling_preset_retro_pixel,
        config = GameUpscalingConfig(
            mode = GameUpscaling.NEAREST,
            strength = 0,
            deblur = 0,
            antiRinging = false,
            minScalePercent = 100
        )
    );
}
