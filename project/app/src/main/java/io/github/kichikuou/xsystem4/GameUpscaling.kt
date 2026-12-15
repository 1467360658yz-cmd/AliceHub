package io.github.kichikuou.xsystem4

import android.content.Context
import android.os.Process
import org.json.JSONObject
import java.io.File
import java.util.Locale
import java.util.concurrent.atomic.AtomicLong

enum class GameUpscaling(
    val key: String,
    val labelRes: Int,
    val descRes: Int,
    val badgeRes: Int,
    val supportsStrength: Boolean,
    val defaultStrength: Int,
    val supportsDeblur: Boolean,
    val supportsEdgeThreshold: Boolean,
    val defaultEdgeThreshold: Int,
    val supportsSoftness: Boolean,
    val defaultSoftness: Int,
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
        supportsEdgeThreshold = false,
        defaultEdgeThreshold = 0,
        supportsSoftness = false,
        defaultSoftness = 0,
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
        supportsEdgeThreshold = true,
        defaultEdgeThreshold = 15,
        supportsSoftness = true,
        defaultSoftness = 0,
        supportsAntiRinging = true,
        defaultMinScalePercent = 120
    ),
    FSR(
        key = "fsr",
        labelRes = R.string.hub_upscaling_fsr,
        descRes = R.string.upscaling_mode_fsr_desc,
        badgeRes = R.string.upscaling_badge_fsr,
        supportsStrength = true,
        defaultStrength = 85,
        supportsDeblur = false,
        supportsEdgeThreshold = true,
        defaultEdgeThreshold = 15,
        supportsSoftness = true,
        defaultSoftness = 0,
        supportsAntiRinging = true,
        defaultMinScalePercent = 100
    ),
    CAS(
        key = "cas",
        labelRes = R.string.hub_upscaling_cas,
        descRes = R.string.upscaling_mode_cas_desc,
        badgeRes = R.string.upscaling_badge_sharp,
        supportsStrength = true,
        defaultStrength = 75,
        supportsDeblur = false,
        supportsEdgeThreshold = true,
        defaultEdgeThreshold = 10,
        supportsSoftness = true,
        defaultSoftness = 0,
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
        supportsEdgeThreshold = false,
        defaultEdgeThreshold = 0,
        supportsSoftness = true,
        defaultSoftness = 0,
        supportsAntiRinging = true,
        defaultMinScalePercent = 100
    ),
    CATMULL_ROM(
        key = "catmull_rom",
        labelRes = R.string.hub_upscaling_catmull_rom,
        descRes = R.string.upscaling_mode_catmull_rom_desc,
        badgeRes = R.string.upscaling_badge_bicubic,
        supportsStrength = true,
        defaultStrength = 0,
        supportsDeblur = false,
        supportsEdgeThreshold = false,
        defaultEdgeThreshold = 0,
        supportsSoftness = true,
        defaultSoftness = 0,
        supportsAntiRinging = true,
        defaultMinScalePercent = 100
    ),
    XBRZ(
        key = "xbrz",
        labelRes = R.string.hub_upscaling_xbrz,
        descRes = R.string.upscaling_mode_xbrz_desc,
        badgeRes = R.string.upscaling_badge_vector,
        supportsStrength = true,
        defaultStrength = 100,
        supportsDeblur = false,
        supportsEdgeThreshold = true,
        defaultEdgeThreshold = 20,
        supportsSoftness = true,
        defaultSoftness = 0,
        supportsAntiRinging = false,
        defaultMinScalePercent = 100
    ),
    SHARP_BILINEAR(
        key = "sharp_bilinear",
        labelRes = R.string.hub_upscaling_sharp_bilinear,
        descRes = R.string.upscaling_mode_sharp_bilinear_desc,
        badgeRes = R.string.upscaling_badge_crisp_pixel,
        supportsStrength = false,
        defaultStrength = 0,
        supportsDeblur = false,
        supportsEdgeThreshold = false,
        defaultEdgeThreshold = 0,
        supportsSoftness = true,
        defaultSoftness = 25,
        supportsAntiRinging = false,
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
        supportsEdgeThreshold = false,
        defaultEdgeThreshold = 0,
        supportsSoftness = false,
        defaultSoftness = 0,
        supportsAntiRinging = false,
        defaultMinScalePercent = 100
    );

    companion object {
        private const val PREFS_NAME = "alicehub_settings"
        private const val KEY_PREFIX = "hub_game_upscaling_"
        private const val CONFIG_FILE_NAME = "upscaling_config.json"
        private val storeLock = Any()
        private val tmpSeq = AtomicLong(0L)

        const val ENV_MODE = "ALICEHUB_UPSCALER"
        const val ENV_STRENGTH = "ALICEHUB_UPSCALER_STRENGTH"
        const val ENV_DEBLUR = "ALICEHUB_UPSCALER_DEBLUR"
        const val ENV_EDGE_THRESHOLD = "ALICEHUB_UPSCALER_EDGE_THRESHOLD"
        const val ENV_SOFTNESS = "ALICEHUB_UPSCALER_SOFTNESS"
        const val ENV_ANTI_RING = "ALICEHUB_UPSCALER_ANTI_RING"
        const val ENV_VIBRANCE = "ALICEHUB_UPSCALER_VIBRANCE"
        const val ENV_GAMMA = "ALICEHUB_UPSCALER_GAMMA"
        const val ENV_MIN_SCALE = "ALICEHUB_UPSCALER_MIN_SCALE"

        const val STRENGTH_MIN = 0
        const val STRENGTH_MAX = 200
        const val DEBLUR_MIN = 0
        const val DEBLUR_MAX = 100
        const val EDGE_THRESHOLD_MIN = 0
        const val EDGE_THRESHOLD_MAX = 100
        const val SOFTNESS_MIN = 0
        const val SOFTNESS_MAX = 100
        const val VIBRANCE_MIN = -50
        const val VIBRANCE_MAX = 50
        const val GAMMA_MIN = 70
        const val GAMMA_MAX = 130
        const val MIN_SCALE_MIN = 100
        const val MIN_SCALE_MAX = 200

        @JvmStatic
        fun fromKey(key: String?): GameUpscaling {
            val token = key?.trim()?.substringBefore(';')?.lowercase(Locale.ROOT)
            return values().firstOrNull { it.key == token } ?: DEFAULT
        }

        private fun prefs(context: Context) =
            context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

        private fun configFile(context: Context): File =
            File(context.filesDir, CONFIG_FILE_NAME)

        private fun readStoreLocked(context: Context): JSONObject {
            val file = configFile(context)
            if (file.isFile) {
                try {
                    val text = file.readText(Charsets.UTF_8)
                    if (text.isNotBlank()) {
                        return JSONObject(text)
                    }
                } catch (_: Throwable) {
                }
            }
            val out = JSONObject()
            try {
                for ((k, v) in prefs(context).all) {
                    if (k.startsWith(KEY_PREFIX) && v is String && v.isNotBlank()) {
                        out.put(k, v)
                    }
                }
            } catch (_: Throwable) {
            }
            return out
        }

        private fun writeStoreLocked(context: Context, store: JSONObject) {
            val cfgFile = configFile(context)
            val pid = Process.myPid()
            val tid = Thread.currentThread().id
            val seq = tmpSeq.incrementAndGet()
            val tmpFile = File(context.filesDir, "$CONFIG_FILE_NAME.$pid.$tid.$seq.tmp")
            val payload = store.toString()
            try {
                context.filesDir.mkdirs()
                tmpFile.writeText(payload, Charsets.UTF_8)
                if (!tmpFile.renameTo(cfgFile)) {
                    cfgFile.writeText(payload, Charsets.UTF_8)
                }
            } catch (_: Throwable) {
            } finally {
                if (tmpFile.exists()) {
                    tmpFile.delete()
                }
            }
        }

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
        fun getConfig(context: Context, instanceKey: String): GameUpscalingConfig {
            val key = KEY_PREFIX + instanceKey
            val raw = synchronized(storeLock) {
                val store = readStoreLocked(context)
                if (store.has(key) && !store.isNull(key)) store.optString(key) else null
            }
            return GameUpscalingConfig.parse(raw)
        }

        @JvmStatic
        fun setConfig(context: Context, instanceKey: String, config: GameUpscalingConfig) {
            val normalized = config.normalized()
            val key = KEY_PREFIX + instanceKey
            synchronized(storeLock) {
                val store = readStoreLocked(context)
                val editor = prefs(context).edit()
                if (normalized.mode == DEFAULT) {
                    store.remove(key)
                    editor.remove(key)
                } else {
                    val serialized = normalized.serialize()
                    store.put(key, serialized)
                    editor.putString(key, serialized)
                }
                writeStoreLocked(context, store)
                editor.apply()
            }
        }

        @JvmStatic
        @JvmOverloads
        fun getConfig(
            context: Context,
            gameDir: File,
            managedRoots: List<File> = AppStorage.gameScanRoots(context)
        ): GameUpscalingConfig {
            val resolvedKey = KEY_PREFIX + resolveInstanceKey(context, gameDir, managedRoots)
            val isManaged = LinkedGameStorage.isInsideManagedRoots(context, gameDir, managedRoots)
            val legacyKey = if (isManaged) KEY_PREFIX + gameDir.name else null
            val raw = synchronized(storeLock) {
                val store = readStoreLocked(context)
                when {
                    store.has(resolvedKey) && !store.isNull(resolvedKey) -> store.optString(resolvedKey)
                    legacyKey != null && store.has(legacyKey) && !store.isNull(legacyKey) -> store.optString(legacyKey)
                    else -> null
                }
            }
            return GameUpscalingConfig.parse(raw)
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
            val resolvedKey = KEY_PREFIX + resolveInstanceKey(context, gameDir, managedRoots)
            val isManaged = LinkedGameStorage.isInsideManagedRoots(context, gameDir, managedRoots)
            val legacyKey = if (isManaged) KEY_PREFIX + gameDir.name else null
            val hasOtherSameName = hasOtherManagedSameName(gameDir, managedRoots)

            synchronized(storeLock) {
                val store = readStoreLocked(context)
                val sp = prefs(context)
                val editor = sp.edit()
                val hasLegacy = legacyKey != null && (store.has(legacyKey) || sp.contains(legacyKey))

                if (normalized.mode == DEFAULT) {
                    if (hasLegacy && hasOtherSameName) {
                        store.put(resolvedKey, DEFAULT.key)
                        editor.putString(resolvedKey, DEFAULT.key)
                    } else {
                        store.remove(resolvedKey)
                        editor.remove(resolvedKey)
                        if (legacyKey != null && !hasOtherSameName) {
                            store.remove(legacyKey)
                            editor.remove(legacyKey)
                        }
                    }
                } else {
                    val serialized = normalized.serialize()
                    store.put(resolvedKey, serialized)
                    editor.putString(resolvedKey, serialized)
                    if (legacyKey != null && !hasOtherSameName) {
                        store.remove(legacyKey)
                        editor.remove(legacyKey)
                    }
                }
                writeStoreLocked(context, store)
                editor.apply()
            }
        }

        @JvmStatic
        @JvmOverloads
        fun clear(
            context: Context,
            gameDir: File,
            managedRoots: List<File> = AppStorage.gameScanRoots(context)
        ) {
            val resolvedKey = KEY_PREFIX + resolveInstanceKey(context, gameDir, managedRoots)
            val removeLegacy = LinkedGameStorage.isInsideManagedRoots(context, gameDir, managedRoots) &&
                !hasOtherManagedSameName(gameDir, managedRoots)
            val legacyKey = KEY_PREFIX + gameDir.name
            synchronized(storeLock) {
                val store = readStoreLocked(context)
                val editor = prefs(context).edit()
                store.remove(resolvedKey)
                editor.remove(resolvedKey)
                if (removeLegacy) {
                    store.remove(legacyKey)
                    editor.remove(legacyKey)
                }
                writeStoreLocked(context, store)
                editor.apply()
            }
        }
    }
}

data class GameUpscalingConfig(
    val mode: GameUpscaling = GameUpscaling.DEFAULT,
    val strength: Int = mode.defaultStrength,
    val deblur: Int = 0,
    val edgeThreshold: Int = mode.defaultEdgeThreshold,
    val softness: Int = mode.defaultSoftness,
    val antiRinging: Boolean = mode.supportsAntiRinging,
    val vibrance: Int = 0,
    val gammaPercent: Int = 100,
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
            edgeThreshold = if (mode.supportsEdgeThreshold) {
                edgeThreshold.coerceIn(GameUpscaling.EDGE_THRESHOLD_MIN, GameUpscaling.EDGE_THRESHOLD_MAX)
            } else {
                0
            },
            softness = if (mode.supportsSoftness) {
                softness.coerceIn(GameUpscaling.SOFTNESS_MIN, GameUpscaling.SOFTNESS_MAX)
            } else {
                0
            },
            antiRinging = if (mode.supportsAntiRinging) antiRinging else false,
            vibrance = vibrance.coerceIn(GameUpscaling.VIBRANCE_MIN, GameUpscaling.VIBRANCE_MAX),
            gammaPercent = gammaPercent.coerceIn(GameUpscaling.GAMMA_MIN, GameUpscaling.GAMMA_MAX),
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
        if (n.mode.supportsStrength) sb.append(";strength=").append(n.strength)
        if (n.mode.supportsDeblur) sb.append(";deblur=").append(n.deblur)
        if (n.mode.supportsEdgeThreshold) sb.append(";edge=").append(n.edgeThreshold)
        if (n.mode.supportsSoftness) sb.append(";soft=").append(n.softness)
        if (n.mode.supportsAntiRinging) sb.append(";ar=").append(if (n.antiRinging) 1 else 0)
        if (n.vibrance != 0) sb.append(";vib=").append(n.vibrance)
        if (n.gammaPercent != 100) sb.append(";gamma=").append(n.gammaPercent)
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
                GameUpscaling.ENV_EDGE_THRESHOLD to "",
                GameUpscaling.ENV_SOFTNESS to "",
                GameUpscaling.ENV_ANTI_RING to "",
                GameUpscaling.ENV_VIBRANCE to "",
                GameUpscaling.ENV_GAMMA to "",
                GameUpscaling.ENV_MIN_SCALE to ""
            )
        }
        return linkedMapOf(
            GameUpscaling.ENV_MODE to n.mode.key,
            GameUpscaling.ENV_STRENGTH to if (n.mode.supportsStrength) n.strength.toString() else "",
            GameUpscaling.ENV_DEBLUR to if (n.mode.supportsDeblur) n.deblur.toString() else "",
            GameUpscaling.ENV_EDGE_THRESHOLD to if (n.mode.supportsEdgeThreshold) n.edgeThreshold.toString() else "",
            GameUpscaling.ENV_SOFTNESS to if (n.mode.supportsSoftness) n.softness.toString() else "",
            GameUpscaling.ENV_ANTI_RING to if (n.mode.supportsAntiRinging) {
                if (n.antiRinging) "1" else "0"
            } else {
                ""
            },
            GameUpscaling.ENV_VIBRANCE to n.vibrance.toString(),
            GameUpscaling.ENV_GAMMA to n.gammaPercent.toString(),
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
                if (n.deblur > 0) "$modeLabel ${n.strength}% · +${n.deblur}%" else "$modeLabel ${n.strength}%"
            }
            GameUpscaling.FSR, GameUpscaling.CAS, GameUpscaling.XBRZ -> "$modeLabel ${n.strength}%"
            GameUpscaling.LANCZOS, GameUpscaling.CATMULL_ROM -> {
                if (n.strength > 0) "$modeLabel +${n.strength}%" else modeLabel
            }
            GameUpscaling.SHARP_BILINEAR -> "$modeLabel ${n.softness}%"
        }
    }

    companion object {
        @JvmField
        val DEFAULT = GameUpscalingConfig(
            mode = GameUpscaling.DEFAULT,
            strength = 0,
            deblur = 0,
            edgeThreshold = 0,
            softness = 0,
            antiRinging = false,
            vibrance = 0,
            gammaPercent = 100,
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
                    edgeThreshold = mode.defaultEdgeThreshold,
                    softness = mode.defaultSoftness,
                    antiRinging = mode.supportsAntiRinging,
                    vibrance = 0,
                    gammaPercent = 100,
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
                    "edge", "edge_threshold" -> v.toIntOrNull()?.let { cfg = cfg.copy(edgeThreshold = it) }
                    "soft", "softness" -> v.toIntOrNull()?.let { cfg = cfg.copy(softness = it) }
                    "ar", "antiring", "anti_ring" -> {
                        val on = v == "1" || v.equals("true", ignoreCase = true)
                        val off = v == "0" || v.equals("false", ignoreCase = true)
                        if (on || off) cfg = cfg.copy(antiRinging = on)
                    }
                    "vib", "vibrance" -> v.toIntOrNull()?.let { cfg = cfg.copy(vibrance = it) }
                    "gamma" -> v.toIntOrNull()?.let { cfg = cfg.copy(gammaPercent = it) }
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
            edgeThreshold = 15,
            softness = 0,
            antiRinging = true,
            vibrance = 0,
            gammaPercent = 100,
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
            edgeThreshold = 20,
            softness = 0,
            antiRinging = true,
            vibrance = 10,
            gammaPercent = 100,
            minScalePercent = 110
        )
    ),
    FSR_ULTRA(
        id = "fsr_ultra",
        labelRes = R.string.upscaling_preset_fsr_ultra,
        config = GameUpscalingConfig(
            mode = GameUpscaling.FSR,
            strength = 95,
            deblur = 0,
            edgeThreshold = 15,
            softness = 0,
            antiRinging = true,
            vibrance = 5,
            gammaPercent = 100,
            minScalePercent = 100
        )
    ),
    SHARP_TEXT(
        id = "sharp_text",
        labelRes = R.string.upscaling_preset_sharp_text,
        config = GameUpscalingConfig(
            mode = GameUpscaling.CAS,
            strength = 85,
            deblur = 0,
            edgeThreshold = 10,
            softness = 0,
            antiRinging = false,
            vibrance = 0,
            gammaPercent = 100,
            minScalePercent = 100
        )
    ),
    SOFT_HD(
        id = "soft_hd",
        labelRes = R.string.upscaling_preset_soft_hd,
        config = GameUpscalingConfig(
            mode = GameUpscaling.CATMULL_ROM,
            strength = 15,
            deblur = 0,
            edgeThreshold = 0,
            softness = 15,
            antiRinging = true,
            vibrance = 5,
            gammaPercent = 100,
            minScalePercent = 100
        )
    ),
    PIXEL_VECTOR(
        id = "pixel_vector",
        labelRes = R.string.upscaling_preset_pixel_vector,
        config = GameUpscalingConfig(
            mode = GameUpscaling.XBRZ,
            strength = 100,
            deblur = 0,
            edgeThreshold = 20,
            softness = 10,
            antiRinging = false,
            vibrance = 0,
            gammaPercent = 100,
            minScalePercent = 100
        )
    ),
    RETRO_SHARP(
        id = "retro_sharp",
        labelRes = R.string.upscaling_preset_retro_sharp,
        config = GameUpscalingConfig(
            mode = GameUpscaling.SHARP_BILINEAR,
            strength = 0,
            deblur = 0,
            edgeThreshold = 0,
            softness = 25,
            antiRinging = false,
            vibrance = 0,
            gammaPercent = 100,
            minScalePercent = 100
        )
    );
}
