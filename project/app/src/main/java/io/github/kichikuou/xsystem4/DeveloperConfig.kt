package io.github.kichikuou.xsystem4

import android.content.Context
import org.json.JSONObject
import java.io.File
import java.util.Locale

/**
 * Cross-process developer settings stored in app-private storage
 * (`filesDir/developer_settings.json`, mode 0600).
 *
 * File-based atomic storage is used instead of SharedPreferences because the game
 * engines run in `:game` while Developer Settings are edited in the main UI process.
 */
object DeveloperConfig {
    private const val CONFIG_FILE_NAME = "developer_settings.json"

    const val VSYNC_AUTO = "auto"
    const val VSYNC_ON = "on"
    const val VSYNC_OFF = "off"

    const val AUDIO_AUTO = "auto"
    const val AUDIO_AAUDIO = "aaudio"
    const val AUDIO_OPENSLES = "openslES"
    const val AUDIO_ANDROID = "android"
    const val AUDIO_DUMMY = "dummy"

    const val RENDERER_AUTO = "auto"
    const val RENDERER_OPENGLES2 = "opengles2"
    const val RENDERER_SOFTWARE = "software"

    const val SAVE_FORMAT_RSM = "rsm"
    const val SAVE_FORMAT_JSON = "json"

    const val MIN_SYS35_DEBUG_LEVEL = 0
    const val MAX_SYS35_DEBUG_LEVEL = 5

    const val DEFAULT_TARGET_FPS = 60
    val TARGET_FPS_OPTIONS = listOf(30, DEFAULT_TARGET_FPS, 90, 120)
    val VSYNC_OPTIONS = listOf(VSYNC_AUTO, VSYNC_ON, VSYNC_OFF)
    val AUDIO_DRIVER_OPTIONS = listOf(AUDIO_AUTO, AUDIO_AAUDIO, AUDIO_OPENSLES, AUDIO_ANDROID, AUDIO_DUMMY)
    val SYS35_RENDERER_OPTIONS = listOf(RENDERER_AUTO, RENDERER_OPENGLES2, RENDERER_SOFTWARE)
    val SYS4_SAVE_FORMAT_OPTIONS = listOf(SAVE_FORMAT_RSM, SAVE_FORMAT_JSON)

    data class Config @JvmOverloads constructor(
        val fullLogEnabled: Boolean = false,
        val sdlVerboseLog: Boolean = false,
        val glesDebugEnabled: Boolean = false,
        val resumeTraceEnabled: Boolean = false,
        val xsystem4EchoMessages: Boolean = false,
        val xsystem35DebugLevel: Int = 0,
        val showPerfHud: Boolean = false,
        val showTouchDebug: Boolean = false,
        val forceRgbaFbo: Boolean = false,
        val vsyncOverride: String = VSYNC_AUTO,
        val audioDriverOverride: String = AUDIO_AUTO,
        val sys35RendererOverride: String = RENDERER_AUTO,
        val sys4SaveFormatOverride: String = SAVE_FORMAT_RSM,
        val extraEngineArgs: String = "",
        val targetFps: Int = DEFAULT_TARGET_FPS,
        val gameTargetFps: Map<String, Int> = emptyMap()
    ) {
        fun targetFpsFor(gameKey: String?): Int =
            gameKey?.let { gameTargetFps[it] } ?: targetFps

        /**
         * Unified engine log level exposed via `ALICEHUB_ENGINE_LOG_LEVEL` to System 1-3 & System 4:
         * 0 = engine default, 1 = Error only, 2 = Warning+, 3 = Info+, 4 = Debug+, 5 = Verbose.
         */
        fun effectiveEngineLogLevel(): Int {
            val clamped = xsystem35DebugLevel.coerceIn(MIN_SYS35_DEBUG_LEVEL, MAX_SYS35_DEBUG_LEVEL)
            return if (fullLogEnabled && clamped == 0) 4 else clamped
        }

        /**
         * Maps the unified 0..5 engine log level to System 3.x `-debuglv 0..5`:
         * 0 (Default) -> 0 (or 4 when fullLogEnabled), 1 (Error) -> 0, 2 (Warn) -> 1,
         * 3 (Info) -> 2, 4 (Debug) -> 4, 5 (Verbose) -> 5.
         */
        fun effectiveXsystem35DebugLevel(): Int = when (xsystem35DebugLevel.coerceIn(MIN_SYS35_DEBUG_LEVEL, MAX_SYS35_DEBUG_LEVEL)) {
            0 -> if (fullLogEnabled) 4 else 0
            1 -> 0
            2 -> 1
            3 -> 2
            4 -> 4
            else -> 5
        }

        fun hasAnyNonDefaultOption(): Boolean = this != Config()

        fun activeOverrideTags(): List<String> {
            val tags = ArrayList<String>()
            if (fullLogEnabled) tags.add("FULL_LOG")
            if (sdlVerboseLog) tags.add("SDL_VERBOSE")
            if (glesDebugEnabled) tags.add("GLES_DEBUG")
            if (resumeTraceEnabled) tags.add("RESUME_TRACE")
            if (xsystem4EchoMessages) tags.add("SYS4_ECHO")
            if (xsystem35DebugLevel > 0) tags.add("LOG_LV=$xsystem35DebugLevel")
            if (showPerfHud) tags.add("PERF_HUD")
            if (showTouchDebug) tags.add("TOUCH_DEBUG")
            if (forceRgbaFbo) tags.add("FORCE_RGBA_FBO")
            if (targetFps != DEFAULT_TARGET_FPS) tags.add("TARGET_FPS=$targetFps")
            if (vsyncOverride != VSYNC_AUTO) tags.add("VSYNC=$vsyncOverride")
            if (audioDriverOverride != AUDIO_AUTO) tags.add("AUDIO=$audioDriverOverride")
            if (sys35RendererOverride != RENDERER_AUTO) tags.add("2D_RENDERER=$sys35RendererOverride")
            if (sys4SaveFormatOverride != SAVE_FORMAT_RSM) tags.add("SAVE_FMT=$sys4SaveFormatOverride")
            if (extraEngineArgs.isNotBlank()) tags.add("EXTRA_ARGS")
            return tags
        }
    }

    private val fileLock = Any()

    private fun configFile(context: Context): File =
        File((context.applicationContext ?: context).filesDir, CONFIG_FILE_NAME)

    fun normalizeVsync(raw: String?): String = when (raw?.trim()?.lowercase(Locale.ROOT)) {
        VSYNC_ON, "1", "true" -> VSYNC_ON
        VSYNC_OFF, "0", "false" -> VSYNC_OFF
        else -> VSYNC_AUTO
    }

    fun normalizeAudioDriver(raw: String?): String = when (raw?.trim()?.lowercase(Locale.ROOT)) {
        AUDIO_AAUDIO -> AUDIO_AAUDIO
        "opensles" -> AUDIO_OPENSLES
        AUDIO_ANDROID -> AUDIO_ANDROID
        AUDIO_DUMMY -> AUDIO_DUMMY
        else -> AUDIO_AUTO
    }

    fun normalizeSys35Renderer(raw: String?): String = when (raw?.trim()?.lowercase(Locale.ROOT)) {
        RENDERER_OPENGLES2 -> RENDERER_OPENGLES2
        RENDERER_SOFTWARE -> RENDERER_SOFTWARE
        else -> RENDERER_AUTO
    }

    fun normalizeSys4SaveFormat(raw: String?): String = when (raw?.trim()?.lowercase(Locale.ROOT)) {
        SAVE_FORMAT_JSON -> SAVE_FORMAT_JSON
        else -> SAVE_FORMAT_RSM
    }

    /**
     * Splits a command-line argument string into tokens, respecting single/double quotes
     * and backslash escapes inside double quotes.
     */
    fun parseExtraArgs(raw: String?): List<String> {
        if (raw.isNullOrBlank()) return emptyList()
        val out = ArrayList<String>()
        val cur = StringBuilder()
        var quote: Char = '\u0000'
        var escaping = false
        var hasToken = false
        for (ch in raw) {
            if (escaping) {
                cur.append(ch)
                escaping = false
                hasToken = true
                continue
            }
            if (ch == '\\' && quote != '\'') {
                escaping = true
                hasToken = true
                continue
            }
            if (quote != '\u0000') {
                if (ch == quote) {
                    quote = '\u0000'
                } else {
                    cur.append(ch)
                }
                hasToken = true
                continue
            }
            when {
                ch == '"' || ch == '\'' -> {
                    quote = ch
                    hasToken = true
                }
                ch.isWhitespace() -> {
                    if (hasToken) {
                        out.add(cur.toString())
                        cur.setLength(0)
                        hasToken = false
                    }
                }
                else -> {
                    cur.append(ch)
                    hasToken = true
                }
            }
        }
        if (escaping) {
            cur.append('\\')
        }
        if (hasToken) {
            out.add(cur.toString())
        }
        return out
    }

    fun load(context: Context): Config = synchronized(fileLock) {
        val file = configFile(context)
        if (!file.isFile) return Config()
        return try {
            fromJson(JSONObject(file.readText(Charsets.UTF_8)))
        } catch (_: Throwable) {
            Config()
        }
    }

    fun save(context: Context, config: Config): Config = synchronized(fileLock) {
        val normalized = config.copy(
            targetFps = config.targetFps.takeIf { it in TARGET_FPS_OPTIONS } ?: DEFAULT_TARGET_FPS,
            gameTargetFps = config.gameTargetFps.filter { (key, fps) -> key.isNotBlank() && fps in TARGET_FPS_OPTIONS },
            xsystem35DebugLevel = config.xsystem35DebugLevel.coerceIn(MIN_SYS35_DEBUG_LEVEL, MAX_SYS35_DEBUG_LEVEL),
            vsyncOverride = normalizeVsync(config.vsyncOverride),
            audioDriverOverride = normalizeAudioDriver(config.audioDriverOverride),
            sys35RendererOverride = normalizeSys35Renderer(config.sys35RendererOverride),
            sys4SaveFormatOverride = normalizeSys4SaveFormat(config.sys4SaveFormatOverride),
            extraEngineArgs = config.extraEngineArgs.trim()
        )
        val file = configFile(context)
        val tmp = File(file.parentFile, "$CONFIG_FILE_NAME.tmp")
        try {
            file.parentFile?.mkdirs()
            tmp.writeText(toJson(normalized).toString(2), Charsets.UTF_8)
            tmp.setReadable(false, false)
            tmp.setReadable(true, true)
            tmp.setWritable(false, false)
            tmp.setWritable(true, true)
            if (!tmp.renameTo(file)) {
                file.writeText(toJson(normalized).toString(2), Charsets.UTF_8)
                tmp.delete()
            }
        } catch (_: Throwable) {
            try {
                tmp.delete()
            } catch (_: Throwable) {
            }
        }
        normalized
    }

    fun update(context: Context, transform: (Config) -> Config): Config = synchronized(fileLock) {
        save(context, transform(load(context)))
    }

    fun reset(context: Context): Config = save(context, Config())

    internal fun toJson(config: Config): JSONObject = JSONObject().apply {
        put("full_log_enabled", config.fullLogEnabled)
        put("sdl_verbose_log", config.sdlVerboseLog)
        put("gles_debug_enabled", config.glesDebugEnabled)
        put("resume_trace_enabled", config.resumeTraceEnabled)
        put("xsystem4_echo_messages", config.xsystem4EchoMessages)
        put("xsystem35_debug_level", config.xsystem35DebugLevel)
        put("show_perf_hud", config.showPerfHud)
        put("show_touch_debug", config.showTouchDebug)
        put("force_rgba_fbo", config.forceRgbaFbo)
        put("target_fps", config.targetFps)
        put("game_target_fps", JSONObject(config.gameTargetFps))
        put("vsync_override", config.vsyncOverride)
        put("audio_driver_override", config.audioDriverOverride)
        put("sys35_renderer_override", config.sys35RendererOverride)
        put("sys4_save_format_override", config.sys4SaveFormatOverride)
        put("extra_engine_args", config.extraEngineArgs)
    }

    internal fun fromJson(root: JSONObject): Config = Config(
        fullLogEnabled = root.optBoolean("full_log_enabled", false),
        sdlVerboseLog = root.optBoolean("sdl_verbose_log", false),
        glesDebugEnabled = root.optBoolean("gles_debug_enabled", false),
        resumeTraceEnabled = root.optBoolean("resume_trace_enabled", false),
        xsystem4EchoMessages = root.optBoolean("xsystem4_echo_messages", false),
        xsystem35DebugLevel = root.optInt("xsystem35_debug_level", 0)
            .coerceIn(MIN_SYS35_DEBUG_LEVEL, MAX_SYS35_DEBUG_LEVEL),
        showPerfHud = root.optBoolean("show_perf_hud", false),
        showTouchDebug = root.optBoolean("show_touch_debug", false),
        forceRgbaFbo = root.optBoolean("force_rgba_fbo", false),
        targetFps = root.optInt("target_fps").takeIf { it in TARGET_FPS_OPTIONS } ?: DEFAULT_TARGET_FPS,
        gameTargetFps = root.optJSONObject("game_target_fps")?.let { overrides ->
            buildMap {
                for (key in overrides.keys()) {
                    val fps = overrides.optInt(key)
                    if (key.isNotBlank() && fps in TARGET_FPS_OPTIONS) put(key, fps)
                }
            }
        } ?: emptyMap(),
        vsyncOverride = normalizeVsync(root.optString("vsync_override", VSYNC_AUTO)),
        audioDriverOverride = normalizeAudioDriver(root.optString("audio_driver_override", AUDIO_AUTO)),
        sys35RendererOverride = normalizeSys35Renderer(root.optString("sys35_renderer_override", RENDERER_AUTO)),
        sys4SaveFormatOverride = normalizeSys4SaveFormat(root.optString("sys4_save_format_override", SAVE_FORMAT_RSM)),
        extraEngineArgs = root.optString("extra_engine_args", "").trim()
    )
}
