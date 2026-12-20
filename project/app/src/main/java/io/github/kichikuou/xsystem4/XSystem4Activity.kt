package io.github.kichikuou.xsystem4

import android.animation.Animator
import android.animation.AnimatorListenerAdapter
import android.app.AlertDialog
import android.app.Dialog
import android.content.ContentValues
import android.content.Context
import android.content.Intent
import android.content.pm.ActivityInfo
import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.graphics.drawable.GradientDrawable
import android.hardware.input.InputManager
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.media.MediaPlayer
import android.media.MediaScannerConnection
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.os.SystemClock
import android.provider.MediaStore
import android.text.InputType
import android.util.Log
import android.util.SparseArray
import android.util.TypedValue
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.PixelCopy
import android.view.SurfaceView
import android.view.View
import android.view.ViewConfiguration
import android.view.ViewGroup
import android.view.Window
import android.view.WindowManager
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.NumberPicker
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import android.window.OnBackInvokedCallback
import android.window.OnBackInvokedDispatcher
import org.libsdl.app.SDLActivity
import org.libsdl.app.SDLSurface
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.math.abs
import kotlin.math.roundToInt

// Intent for this activity must have the following extras:
// - EXTRA_GAME_ROOT (string): A path to the game installation.
// - EXTRA_SAVE_DIR (string): A path to a directory where save files are stored.
// Optional extras: EXTRA_BOOT_ENTRY, EXTRA_TEXT_ENCODING and EXTRA_GAME_FONT (path of the
// font file picked in the game's font settings; empty means the engine default font).
// EXTRA_UPSCALING selects the output filter at launch.
class XSystem4Activity : SDLActivity() {
    companion object {
        const val EXTRA_GAME_ROOT = "GAME_ROOT"
        const val EXTRA_SAVE_DIR = "SAVE_DIR"
        const val EXTRA_BOOT_ENTRY = "BOOT_ENTRY"
        const val EXTRA_TEXT_ENCODING = "TEXT_ENCODING"
        const val EXTRA_GAME_FONT = "GAME_FONT"
        const val EXTRA_GAME_FONT_ID = "GAME_FONT_ID"
        const val EXTRA_INSTANCE_KEY = "INSTANCE_KEY"
        const val EXTRA_UPSCALING = "UPSCALING"

        @JvmStatic
        fun resolveSystem4LaunchArg(gameRoot: String, bootEntry: String?): String =
            System4BootEntry.resolveLaunchTarget(java.io.File(gameRoot), bootEntry).path

        /**
         * Appends the per-game font override to the engine command line. Both faces are
         * pointed at the same file so all text rendered by the engine uses the picked font.
         */
        @JvmStatic
        fun appendDeveloperSystem4Args(
            args: MutableList<String>,
            devConfig: DeveloperConfig.Config
        ) {
            if (devConfig.xsystem4EchoMessages) {
                args.add("--echo-message")
            }
            args.addAll(DeveloperConfig.parseExtraArgs(devConfig.extraEngineArgs))
        }

        @JvmStatic
        fun appendDeveloperSystem35Args(
            args: MutableList<String>,
            devConfig: DeveloperConfig.Config
        ) {
            val dbgLv = devConfig.effectiveXsystem35DebugLevel()
            if (dbgLv > 0) {
                args.add("-debuglv")
                args.add(dbgLv.toString())
            }
            if (devConfig.sys35RendererOverride != DeveloperConfig.RENDERER_AUTO) {
                args.add("-renderer")
                args.add(devConfig.sys35RendererOverride)
            }
            args.addAll(DeveloperConfig.parseExtraArgs(devConfig.extraEngineArgs))
        }

        @JvmStatic
        fun resolveSystem4SaveFormat(devConfig: DeveloperConfig.Config): String =
            if (devConfig.sys4SaveFormatOverride == DeveloperConfig.SAVE_FORMAT_JSON) {
                DeveloperConfig.SAVE_FORMAT_JSON
            } else {
                DeveloperConfig.SAVE_FORMAT_RSM
            }

        @JvmStatic
        fun appendGameFontArgs(args: MutableList<String>, fontPath: String?, system35: Boolean) {
            if (fontPath.isNullOrBlank()) return
            if (system35) {
                args.add("-ttfont_gothic")
                args.add(fontPath)
                args.add("-ttfont_mincho")
                args.add(fontPath)
            } else {
                args.add("--font-gothic")
                args.add(fontPath)
                args.add("--font-mincho")
                args.add(fontPath)
            }
        }

        @JvmStatic
        @JvmName("normalizeInputNumberBounds")
        internal fun normalizeInputNumberBounds(min: Int, max: Int, initial: Int): Triple<Int, Int, Int> {
            val low = minOf(min, max)
            val high = maxOf(min, max)
            return Triple(low, high, initial.coerceIn(low, high))
        }

        @JvmStatic
        @JvmName("parseClampedInputNumber")
        internal fun parseClampedInputNumber(text: String?, low: Int, high: Int, fallback: Int): Int {
            val parsed = text?.trim()?.toIntOrNull() ?: fallback
            return parsed.coerceIn(low, high)
        }
        const val COMMAND_OPEN_PLAYING_MANUAL = 0x8000  // xsystem4/src/hll/SystemService.c
        const val COMMAND_SHOW_WAIT_MESSAGE = 0x8001
        const val COMMAND_TOGGLE_CTRL_OVERLAY = 0x8002  // xsystem4/src/input.c
        const val COMMAND_MOVIE_SKIP_STATE = 0x8003  // xsystem4/src/input.c
        const val COMMAND_CURSOR_STATE = 0x8004      // xsystem4/src/input.c
        const val COMMAND_GAMEPAD_UI_EVENT = 0x8005  // xsystem4/src/input.c

        private const val GAMEPAD_UI_EMU_CMD = 1
        private const val GAMEPAD_UI_CONTROLLER_COUNT = 2
        private const val REQ_GAMEPAD_EDITOR = 4096
        private const val MOVIE_SKIP_UI_HIDDEN = 0
        private const val SDL_MESSAGEBOX_ERROR = 0x00000010
        private const val SDL_BUTTON_RETURNKEY_DEFAULT = 0x00000001
        private const val SDL_BUTTON_ESCAPEKEY_DEFAULT = 0x00000002
        private const val SDL_DESTROY_WATCHDOG_MS = 1500L
        private const val SENTINEL_ALICEHUB_QUIT = "__ALICEHUB_QUIT__"
        private const val SENTINEL_ALICEHUB_RESET = "__ALICEHUB_RESET__"
        const val QUICK_SAVE_DEFAULT_SLOT = 1

        private val screenshotExecutor = java.util.concurrent.Executors.newSingleThreadExecutor { r ->
            Thread(r, "XSystem4Screenshot").apply { isDaemon = true }
        }

        private val quickSaveExecutor = java.util.concurrent.Executors.newSingleThreadExecutor { r ->
            Thread(r, "XSystem4QuickSave").apply { isDaemon = true }
        }

        /**
         * Guard the blocking SDLActivity.onDestroy() join. A paused SDL thread can fail to
         * process the quit request, which would otherwise leave the whole :game process alive
         * after its task is dismissed. The watchdog waits for a graceful exit first and kills
         * only this process if the native thread is still stuck after [timeoutMs].
         */
        @JvmStatic
        @JvmOverloads
        @JvmName("armSdlDestroyWatchdog")
        internal fun armSdlDestroyWatchdog(
            sdlThread: Thread?,
            timeoutMs: Long = SDL_DESTROY_WATCHDOG_MS
        ): Thread? {
            if (sdlThread == null || !sdlThread.isAlive) return null
            val watchdog = Thread({
                try {
                    sdlThread.join(timeoutMs.coerceAtLeast(1L))
                } catch (_: InterruptedException) {
                    return@Thread
                }
                if (sdlThread.isAlive) {
                    Log.w("XSystem4Activity", "SDL thread did not exit during destroy; killing game process")
                    Process.killProcess(Process.myPid())
                }
            }, "GameDestroyWatchdog")
            watchdog.isDaemon = true
            watchdog.start()
            return watchdog
        }

        @JvmStatic
        @JvmName("formatQuickSaveShortcutToast")
        internal fun formatQuickSaveShortcutToast(
            context: Context,
            isLoad: Boolean,
            result: GameModifierBridge.QuickSaveOpResult
        ): String {
            val slot = if (result.slot > 0) result.slot else QUICK_SAVE_DEFAULT_SLOT
            if (result.ok) {
                return if (isLoad) {
                    GamepadBridge.tr(
                        context,
                        "已读取即时存档 (槽位 $slot)",
                        "クイックロードしました (スロット $slot)",
                        "Quick Loaded (Slot $slot)"
                    )
                } else {
                    GamepadBridge.tr(
                        context,
                        "已即时存档 (槽位 $slot)",
                        "クイックセーブしました (スロット $slot)",
                        "Quick Saved (Slot $slot)"
                    )
                }
            }
            return when (result.error) {
                "slot_empty" -> GamepadBridge.tr(
                    context,
                    "槽位 $slot 暂无即时存档",
                    "スロット $slot にクイックセーブがありません",
                    "Slot $slot is empty"
                )
                "movie_playing" -> GamepadBridge.tr(
                    context,
                    "视频播放期间无法即时存档",
                    "動画再生中はクイックセーブできません",
                    "Unavailable during movie playback"
                )
                "ain_mismatch" -> GamepadBridge.tr(
                    context,
                    "槽位 $slot 存档与当前游戏版本不匹配",
                    "スロット $slot は現在のゲームと一致しません",
                    "Slot $slot is incompatible with this game version"
                )
                "timeout" -> GamepadBridge.tr(
                    context,
                    "游戏正忙，请稍后重试",
                    "ゲームがビジー状態です。再試行してください",
                    "Game is busy, please try again"
                )
                "busy" -> GamepadBridge.tr(
                    context,
                    "操作进行中，请稍候",
                    "処理中です",
                    "Operation in progress"
                )
                "unsupported" -> GamepadBridge.tr(
                    context,
                    "当前引擎暂不支持即时存档",
                    "このエンジンではクイックセーブ未対応です",
                    "Quick Save is not supported by this engine"
                )
                else -> if (isLoad) {
                    GamepadBridge.tr(
                        context,
                        "即时读档失败",
                        "クイックロードに失敗しました",
                        "Quick Load failed"
                    )
                } else {
                    GamepadBridge.tr(
                        context,
                        "即时存档失败",
                        "クイックセーブに失敗しました",
                        "Quick Save failed"
                    )
                }
            }
        }

        @JvmStatic
        @JvmName("formatCleanScreenshotSavedMessage")
        internal fun formatCleanScreenshotSavedMessage(
            context: Context,
            displayName: String,
            savedToGallery: Boolean,
            locationLabel: String
        ): String {
            return if (savedToGallery) {
                GamepadBridge.tr(
                    context,
                    "纯净截图已保存至相册 ($locationLabel)：$displayName",
                    "クリーンショットをアルバム ($locationLabel) に保存：$displayName",
                    "Clean screenshot saved to $locationLabel: $displayName"
                )
            } else {
                GamepadBridge.tr(
                    context,
                    "纯净截图已保存至 $locationLabel：$displayName",
                    "クリーンショットを $locationLabel に保存：$displayName",
                    "Clean screenshot saved to $locationLabel: $displayName"
                )
            }
        }

        private val INVALID_FILENAME_CHARS = Regex("[/\\\\:*?\"<>|\\x00-\\x1F]+")
        private val WHITESPACE_RUN = Regex("\\s+")

        @JvmStatic
        @JvmName("sanitizeScreenshotGameName")
        internal fun sanitizeScreenshotGameName(raw: String?): String {
            if (raw.isNullOrBlank()) return "Game"
            val cleaned = raw
                .trim()
                .replace(INVALID_FILENAME_CHARS, "_")
                .replace(WHITESPACE_RUN, "_")
                .replace(Regex("_+"), "_")
                .trim('_', '.')
            if (cleaned.isEmpty()) return "Game"
            return if (cleaned.length > 48) cleaned.substring(0, 48).trimEnd('_', '.') else cleaned
        }

        @JvmStatic
        @JvmName("buildCleanScreenshotFileName")
        internal fun buildCleanScreenshotFileName(
            gameName: String?,
            timestampMs: Long = System.currentTimeMillis()
        ): String {
            val safeName = sanitizeScreenshotGameName(gameName)
            val stamp = SimpleDateFormat("yyyyMMdd_HHmmss_SSS", Locale.US).format(Date(timestampMs))
            return "AliceHub_${safeName}_${stamp}.png"
        }

        @JvmStatic
        @JvmName("releaseActiveInputsInternal")
        internal fun releaseActiveInputsInternal(
            isLegacySystem3: Boolean,
            clearCtrlSkip: () -> Unit,
            releaseVirtualGamepad: () -> Unit,
            clearNativeVirtualInputs: () -> Unit,
            clearNativeControllerKeys: () -> Unit
        ) {
            clearCtrlSkip()
            releaseVirtualGamepad()
            if (!isLegacySystem3) {
                try {
                    clearNativeVirtualInputs()
                } catch (_: Throwable) {
                }
                try {
                    clearNativeControllerKeys()
                } catch (_: Throwable) {
                }
            }
        }

        @JvmField
        internal val ALL_UPSCALING_ENV_KEYS = arrayOf(
            GameUpscaling.ENV_MODE,
            GameUpscaling.ENV_STRENGTH,
            GameUpscaling.ENV_DEBLUR,
            GameUpscaling.ENV_EDGE_THRESHOLD,
            GameUpscaling.ENV_SOFTNESS,
            GameUpscaling.ENV_ANTI_RING,
            GameUpscaling.ENV_VIBRANCE,
            GameUpscaling.ENV_GAMMA,
            GameUpscaling.ENV_MIN_SCALE
        )

        @JvmStatic
        @JvmName("supportsLiveUpscalingReload")
        internal fun supportsLiveUpscalingReload(isLegacySystem3: Boolean): Boolean =
            true

        @JvmStatic
        @JvmName("applyUpscalingEnvInternal")
        internal fun applyUpscalingEnvInternal(
            config: GameUpscalingConfig,
            setEnv: (String, String) -> Unit
        ): GameUpscalingConfig {
            val normalized = config.normalized()
            val envMap = normalized.toEnvironmentMap()
            for (envKey in ALL_UPSCALING_ENV_KEYS) {
                setEnv(envKey, envMap[envKey].orEmpty())
            }
            return normalized
        }

        @JvmStatic
        @JvmName("applyLiveUpscalingInternal")
        internal fun applyLiveUpscalingInternal(
            isLegacySystem3: Boolean,
            config: GameUpscalingConfig,
            setEnv: (String, String) -> Unit,
            writeRunningUpscaling: (GameUpscalingConfig) -> Unit,
            reloadNative: () -> Unit,
            requestRedraw: () -> Unit
        ): GameUpscalingConfig? {
            if (!supportsLiveUpscalingReload(isLegacySystem3)) return null
            val normalized = applyUpscalingEnvInternal(config, setEnv)
            writeRunningUpscaling(normalized)
            reloadNative()
            requestRedraw()
            return normalized
        }

        @JvmStatic
        @JvmName("syncUpscalingFromConfigInternal")
        internal fun syncUpscalingFromConfigInternal(
            isLegacySystem3: Boolean,
            gameRoot: java.io.File?,
            currentConfig: GameUpscalingConfig,
            readConfig: (java.io.File) -> GameUpscalingConfig,
            setEnv: (String, String) -> Unit,
            writeRunningUpscaling: (GameUpscalingConfig) -> Unit,
            reloadNative: () -> Unit,
            requestRedraw: () -> Unit
        ): GameUpscalingConfig? {
            if (!supportsLiveUpscalingReload(isLegacySystem3) || gameRoot == null) return null
            val latest = readConfig(gameRoot).normalized()
            if (latest == currentConfig.normalized()) return null
            return applyLiveUpscalingInternal(
                isLegacySystem3 = isLegacySystem3,
                config = latest,
                setEnv = setEnv,
                writeRunningUpscaling = writeRunningUpscaling,
                reloadNative = reloadNative,
                requestRedraw = requestRedraw
            )
        }
    }

    @Volatile
    private var launchedGameRoot: String? = null
    @Volatile
    private var launchedSaveDir: String? = null
    @Volatile
    private var launchedBootEntry: String? = null
    @Volatile
    private var launchedTextEncoding: String? = null
    @Volatile
    private var launchedGameFont: String? = null
    @Volatile
    private var launchedGameFontId: String? = null
    @Volatile
    private var fontIdResolveInFlight: Boolean = false
    @Volatile
    private var launchedInstanceKey: String? = null
    @Volatile
    private var launchedUpscaling = GameUpscalingConfig.DEFAULT

    private external fun nativeRequestRedraw()
    private external fun nativePartsTextInputSession(): Int

    override fun getPartsTextInputSession(): Int {
        return if (isLegacySystem3Game || isSystem3xGame()) 0 else nativePartsTextInputSession()
    }

    external override fun sendPartsTextInput(session: Int, text: ByteArray?, composing: Boolean, backspaces: Int)

    internal fun requestNativeRedrawSafely() {
        if (isFinishing || isDestroyed || isSystem3xGame()) {
            return
        }
        try {
            nativeRequestRedraw()
        } catch (_: UnsatisfiedLinkError) {
        } catch (_: Throwable) {
        }
    }

    private var loadingLabel: TextView? = null
    private var modifierOverlay: FloatingModifierOverlay? = null
    private var developerDebugHud: DeveloperDebugHud? = null
    private var launchConfig = DeveloperConfig.Config()
    val targetFps: Int get() = launchConfig.targetFps
    private var aiTranslatorOverlay: FloatingTranslatorOverlay? = null
    private var isActivityResumed = false
    private var ctrlOverlayContainer: FrameLayout? = null
    private var ctrlPill: TextView? = null
    private var screenshotOverlayContainer: FrameLayout? = null
    private var screenshotOverlayBtn: ImageView? = null
    private var screenshotOverlayDragging: Boolean = false
    private var screenshotOverlayLastLayoutW: Int = 0
    private var screenshotOverlayLastLayoutH: Int = 0
    @Volatile
    private var screenshotInFlight: Boolean = false
    @Volatile
    private var quickSaveInFlight: Boolean = false
    private var screenshotBannerView: View? = null
    private var screenshotBannerDismissRunnable: Runnable? = null
    @Volatile
    private var ctrlSkipLatched: Boolean = false
    @Volatile
    private var lastTouchCancelledUptimeMs: Long = 0L
    @Volatile
    private var lastSyncedConfigSeq: Int = -1
    private var activeMessageBoxDialog: Dialog? = null
    private var activeInputDialog: Dialog? = null
    @Volatile private var activeInputWaitCanceller: (() -> Unit)? = null
    @Volatile private var isDestroying: Boolean = false
    private var messageboxDone: Boolean = true
    private var lastBackDispatchMs: Long = 0L
    private var backHandledInCurrentGesture: Boolean = false
    private var backInvokedCallback: Any? = null

    private var virtualCursorView: VirtualCursorOverlayView? = null
    private var virtualGamepadView: VirtualGamepadView? = null
    @Volatile
    private var activeGamepadProfile: GamepadProfile = GamepadProfile()
    @Volatile
    private var nativePadCount: Int = 0
    private var lastReportedConnectedPads: Int = 0
    private var inputDeviceListener: InputManager.InputDeviceListener? = null
    private val xsystem35Midi by lazy { XSystem35MidiPlayer(this) }
    private val motionAxesScratch = FloatArray(8)

    private var cachedEngineRootPath: String? = null
    private var cachedIsSystem3x: Boolean = false
    private var cachedIsLegacySystem3: Boolean = false
    private var cachedClassifiedKey: String? = null
    private var cachedClassifiedGameId: String? = null
    private var cachedAccentKey: String? = null
    private var cachedAccentColor: Int = 0

    private fun ensureEngineFlagsCached() {
        val root = effectiveGameRootFile()
        val key = root?.path.orEmpty()
        if (cachedEngineRootPath == key) return
        if (root == null || !root.isDirectory) {
            cachedIsSystem3x = false
            cachedIsLegacySystem3 = false
            cachedEngineRootPath = key
            return
        }
        val fileNames = root.listFiles()?.mapNotNull { if (it.isFile) it.name else null }.orEmpty()
        cachedIsLegacySystem3 = GameCatalog.isLegacySystem3GameFiles(fileNames)
        cachedIsSystem3x = cachedIsLegacySystem3 || GameCatalog.isSystem3xGameFiles(fileNames)
        cachedEngineRootPath = key
    }

    fun currentGameRoot(): String? = launchedGameRoot

    fun currentSaveDir(): String? = launchedSaveDir

    fun getCurrentUpscalingConfig(): GameUpscalingConfig = launchedUpscaling

    fun getCurrentGameRootFile(): java.io.File? = effectiveGameRootFile()

    fun supportsLiveUpscaling(): Boolean = supportsLiveUpscalingReload(isLegacySystem3Game)

    private fun setProcessEnvSafely(key: String, value: String) {
        try {
            SDLActivity.nativeSetenv(key, value)
        } catch (_: Throwable) {
            try {
                android.system.Os.setenv(key, value, true)
            } catch (_: Throwable) {
            }
        }
    }

    fun applyAndReloadUpscaling(config: GameUpscalingConfig): Boolean {
        val applied = applyLiveUpscalingInternal(
            isLegacySystem3 = isLegacySystem3Game,
            config = config,
            setEnv = ::setProcessEnvSafely,
            writeRunningUpscaling = { cfg ->
                launchedUpscaling = cfg
                GameCatalog.writeRunningUpscaling(this, cfg)
            },
            reloadNative = GameModifierBridge::reloadUpscalerNative,
            requestRedraw = ::requestNativeRedrawSafely
        ) ?: return false
        launchedUpscaling = applied
        return true
    }

    fun reloadUpscalingFromConfig(): Boolean {
        val applied = syncUpscalingFromConfigInternal(
            isLegacySystem3 = isLegacySystem3Game,
            gameRoot = effectiveGameRootFile(),
            currentConfig = launchedUpscaling,
            readConfig = { dir -> GameUpscaling.getConfig(this, dir) },
            setEnv = ::setProcessEnvSafely,
            writeRunningUpscaling = { cfg ->
                launchedUpscaling = cfg
                GameCatalog.writeRunningUpscaling(this, cfg)
            },
            reloadNative = GameModifierBridge::reloadUpscalerNative,
            requestRedraw = ::requestNativeRedrawSafely
        ) ?: return false
        launchedUpscaling = applied
        return true
    }

    private fun effectiveGameRootFile(): java.io.File? =
        (currentGameRoot() ?: intent?.getStringExtra(EXTRA_GAME_ROOT))
            ?.takeIf { it.isNotBlank() }
            ?.let { java.io.File(it) }

    private fun effectiveSaveDirFile(): java.io.File? =
        (currentSaveDir() ?: intent?.getStringExtra(EXTRA_SAVE_DIR))
            ?.takeIf { it.isNotBlank() }
            ?.let { java.io.File(it) }

    override fun attachBaseContext(newBase: Context) {
        super.attachBaseContext(AppSettings.wrapThemeContext(newBase))
    }

    private fun dp(v: Int): Int =
        (v * resources.displayMetrics.density).toInt()

    fun isRance10Game(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isRance10GameDir(root, saveDir?.name, saveDir)
    }

    fun isDohnaDohnaGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isDohnaDohnaGameDir(root, saveDir?.name, saveDir)
    }

    fun isEvenicleGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isEvenicleGameDir(root, saveDir?.name, saveDir)
    }

    fun isEvenicleFamilyGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isEvenicleFamilyGameDir(root, saveDir?.name, saveDir)
    }

    fun currentGenericModifierGameId(): String? {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.resolveGenericModifierGameId(root, saveDir?.name, saveDir)
    }

    fun isSengokuRanceGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isSengokuRanceGameDir(root, saveDir?.name, saveDir)
    }

    fun isRance01Game(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isRance01GameDir(root, saveDir?.name, saveDir)
    }

    fun isRance02Game(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isRance02GameDir(root, saveDir?.name, saveDir)
    }

    fun isRance03Game(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isRance03GameDir(root, saveDir?.name, saveDir)
    }

    fun isRance06Game(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isRance06GameDir(root, saveDir?.name, saveDir)
    }

    fun isRance08Game(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isRance08GameDir(root, saveDir?.name, saveDir)
    }

    fun isRance09Game(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isRance09GameDir(root, saveDir?.name, saveDir)
    }

    fun isEscalayerGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isEscalayerGameDir(root, saveDir?.name, saveDir)
    }

    fun isEscalayerRebootGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isEscalayerRebootGameDir(root, saveDir?.name, saveDir)
    }

    fun isGalzooGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isGalzooGameDir(root, saveDir?.name, saveDir)
    }

    fun isIxsealGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isIxsealGameDir(root, saveDir?.name, saveDir)
    }

    fun isHarukaGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isHarukaGameDir(root, saveDir?.name, saveDir)
    }

    fun isTsumashiboriGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isTsumashiboriGameDir(root, saveDir?.name, saveDir)
    }

    fun isNonModifierBuiltInGame(): Boolean {
        val root = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        return GameModifierBridge.isNonModifierBuiltInGameDir(root, saveDir?.name, saveDir)
    }

    fun isSystem3xGame(): Boolean {
        ensureEngineFlagsCached()
        return cachedIsSystem3x
    }

    internal fun isLegacySystem3GameCached(): Boolean {
        ensureEngineFlagsCached()
        return cachedIsLegacySystem3
    }

    private val isLegacySystem3Game: Boolean
        get() = isLegacySystem3GameCached()

    private fun currentLegacySystem3ModifierId(): String? =
        currentGenericModifierGameId()?.takeIf { GenericModifierRegistry.find(it)?.isSystem3 == true }

    private fun currentSystem35ModifierId(): String? =
        currentGenericModifierGameId()?.takeIf { GenericModifierRegistry.find(it)?.isSystem35 == true }

    private fun syncAllLocksToNative() {
        if (isLegacySystem3Game) {
            val sys3ModId = currentLegacySystem3ModifierId()
            if (sys3ModId != null) {
                val mask = GameModifierBridge.getSavedGenericLockMask(this, sys3ModId)
                try {
                    GameModifierBridge.nativeSetGameLiveLocks(sys3ModId, mask)
                    SDLActivity.nativeSetenv("ALICEHUB_SYS3_MODIFIER_LOCKS", mask.toString())
                } catch (_: Throwable) {
                }
            }
            return
        }
        if (isSystem3xGame()) {
            val gid = currentSystem35ModifierId()
            val mask = when {
                gid != null -> GameModifierBridge.getSavedGenericLockMask(this, gid)
                isEscalayerGame() -> GameModifierBridge.getSavedEscLockMask(this)
                else -> 0
            }
            GameModifierBridge.nativeSetLiveLocks(mask)
            return
        }
        GameModifierBridge.syncAllSavedSystem4LocksToNative(this)
    }

    private fun applyImmersiveFullscreen() {
        val win = window ?: return
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            val lp = win.attributes
            if (lp.layoutInDisplayCutoutMode != WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES) {
                lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
                win.attributes = lp
            }
        }
        @Suppress("DEPRECATION")
        val flags = View.SYSTEM_UI_FLAG_FULLSCREEN or
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION or
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE
        @Suppress("DEPRECATION")
        win.decorView.systemUiVisibility = flags
        win.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN)
        win.clearFlags(WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN)
        mFullscreenModeActive = true
    }

    // SDL requests FULL_USER for a resizable window without an orientation hint, which lets a
    // launch from a portrait-held device start in portrait. Every supported game is landscape.
    override fun setOrientationBis(w: Int, h: Int, resizable: Boolean, hint: String?) {
        requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
    }

    override fun applyKeepScreenOnCommand(enabled: Boolean) {
        val win = window ?: return
        GameScreenOn.applyFromSettings(this, win)
    }

    override fun createSDLSurface(context: Context): SDLSurface = SDLSurface(context, targetFps)

    override fun onCreate(savedInstanceState: Bundle?) {
        ErrorReportKit.installUncaughtExceptionHandler(this)
        ErrorReportKit.ensureSeenBaselineInitialized(this, offsetMs = -1000L)
        val root = (intent?.getStringExtra(EXTRA_GAME_ROOT)
            ?: savedInstanceState?.getString(EXTRA_GAME_ROOT))
            ?.takeIf { it.isNotBlank() }
            ?.let { AppStorage.resolveGamePath(this, it) }
        val saveDir = (intent?.getStringExtra(EXTRA_SAVE_DIR)
            ?: savedInstanceState?.getString(EXTRA_SAVE_DIR))
            ?.takeIf { it.isNotBlank() }
            ?.let { AppStorage.resolveSavePath(this, it, forLaunch = true) }
        val bootEntry = (intent?.getStringExtra(EXTRA_BOOT_ENTRY)
            ?: savedInstanceState?.getString(EXTRA_BOOT_ENTRY))
            ?.takeIf { it.isNotBlank() }
        val textEncoding = GameTextEncoding.normalize(
            intent?.getStringExtra(EXTRA_TEXT_ENCODING)
                ?: savedInstanceState?.getString(EXTRA_TEXT_ENCODING)
        )
        if (root.isNullOrEmpty() || saveDir.isNullOrEmpty()) {
            super.onCreate(savedInstanceState)
            finish()
            return
        }
        launchedGameRoot = root
        launchedSaveDir = saveDir
        launchedBootEntry = bootEntry
        launchedTextEncoding = textEncoding.ifEmpty { null }
        launchedGameFont = (intent?.getStringExtra(EXTRA_GAME_FONT)
            ?: savedInstanceState?.getString(EXTRA_GAME_FONT))
            ?.takeIf { it.isNotBlank() }
        launchedGameFontId = if (launchedGameFont == null) {
            FontAdjustments.DEFAULT_FONT_ID
        } else {
            (intent?.getStringExtra(EXTRA_GAME_FONT_ID)
                ?: savedInstanceState?.getString(EXTRA_GAME_FONT_ID))
                ?.takeIf { it.isNotBlank() }
                ?: FontAdjustments.peekCachedFontIdForPath(this, launchedGameFont)
        }
        launchedInstanceKey = (intent?.getStringExtra(EXTRA_INSTANCE_KEY)
            ?: savedInstanceState?.getString(EXTRA_INSTANCE_KEY))
            ?.takeIf { it.isNotBlank() }
        launchedUpscaling = GameUpscalingConfig.parse(
            intent?.getStringExtra(EXTRA_UPSCALING) ?: savedInstanceState?.getString(EXTRA_UPSCALING)
        )
        // SDL constructs the surface in super.onCreate(), before the SDL thread calls getArguments().
        // Both must use the same launch-time value, including after a surface recreation.
        launchConfig = DeveloperConfig.load(this)
        GameCatalog.writeRunningTargetFps(this, targetFps)
        GameCatalog.writeRunningUpscaling(this, launchedUpscaling)
        GameCatalog.writeRunningGameRoot(this, root)
        if (!isLegacySystem3Game) {
            GameCatalog.writeRunningTextEncoding(this, textEncoding)
            GameCatalog.writeRunningGameFont(this, launchedGameFont)
            if (!isSystem3xGame()) {
                GameCatalog.writeRunningLaunchTarget(this, resolveSystem4LaunchArg(root, bootEntry))
            }
        }

        super.onCreate(savedInstanceState)
        // Apply immersive fullscreen directly without blocking UI thread on SDL wait(500)
        applyImmersiveFullscreen()
        GameScreenOn.apply(window, launchConfig.keepScreenOn)
        val devCfg = launchConfig
        if (devCfg.resumeTraceEnabled || devCfg.fullLogEnabled) {
            val appCtx = applicationContext
            SDLActivity.setResumeTraceOverride(true) { line ->
                if (devCfg.fullLogEnabled) {
                    DeveloperLogger.appendLine(appCtx, "AliceHubResume", "DEBUG", line)
                }
            }
        } else {
            SDLActivity.setResumeTraceOverride(false, null)
        }
        if (isLegacySystem3Game) {
            GameModifierBridge.markAlreadyLoaded(isSystem35 = false, isSystem3 = true)
            try {
                syncAllLocksToNative()
                lastSyncedConfigSeq = GameModifierBridge.getConfigSeq(this)
            } catch (_: Throwable) {
            }
            ensureAiTranslatorAttached()
            ensureScreenshotOverlayAttached()
            if (modifierOverlay == null) {
                modifierOverlay = FloatingModifierOverlay(this).also { it.attach() }
            }
            if (devCfg.showPerfHud || devCfg.showTouchDebug) {
                window.decorView.postDelayed({ ensureDeveloperHudAttached(devCfg) }, 800L)
            }
            registerModernBackCallback()
            return
        }
        val label = TextView(this).apply {
            text = getString(R.string.loading_game)
            setTextColor(Color.WHITE)
            setBackgroundColor(0x99000000.toInt())
            val padding = dp(12)
            setPadding(padding, padding, padding, padding)
            visibility = View.GONE
        }
        loadingLabel = label
        addContentView(label, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.END))
        val sys3x = isSystem3xGame()
        GameModifierBridge.markAlreadyLoaded(isSystem35 = sys3x)
        try {
            GameModifierBridge.syncNativeConfigPath(this)
            val scaleKey = currentUiScaleGameKey()
            syncUiScaleToNativeWithoutBlockingUi(scaleKey)
            GameModifierBridge.syncGameSpeedToNative(this, scaleKey)
            GameModifierBridge.syncAudioMixerToNative(this, scaleKey)
            syncAllLocksToNative()
            lastSyncedConfigSeq = GameModifierBridge.getConfigSeq(this)
            activeGamepadProfile = GamepadBridge.loadAndSyncToNative(this, currentGamepadProfileKey())
        } catch (_: Throwable) {
        }
        registerControllerListener()
        ensureAiTranslatorAttached()
        window.decorView.postDelayed({ ensureOverlaysAttached() }, 1800L)
        registerModernBackCallback()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        launchedGameRoot?.let { outState.putString(EXTRA_GAME_ROOT, it) }
        launchedSaveDir?.let { outState.putString(EXTRA_SAVE_DIR, it) }
        launchedBootEntry?.let { outState.putString(EXTRA_BOOT_ENTRY, it) }
        launchedTextEncoding?.let { outState.putString(EXTRA_TEXT_ENCODING, it) }
        launchedGameFont?.let { outState.putString(EXTRA_GAME_FONT, it) }
        launchedGameFontId?.let { outState.putString(EXTRA_GAME_FONT_ID, it) }
        launchedInstanceKey?.let { outState.putString(EXTRA_INSTANCE_KEY, it) }
        outState.putString(EXTRA_UPSCALING, launchedUpscaling.serialize())
    }

    fun currentGamepadProfileKey(): String? =
        GamepadBridge.normalizeGameProfileKey(launchedInstanceKey ?: currentGameRoot())

    fun currentUiScaleGameKey(): String? =
        GameModifierBridge.normalizeUiScaleGameKey(
            launchedInstanceKey ?: effectiveGameRootFile()?.name ?: effectiveSaveDirFile()?.name
        )

    fun currentGameFontPath(): String? = launchedGameFont

    fun currentGameFontIdOrNull(): String? = launchedGameFontId

    private fun syncUiScaleToNativeWithoutBlockingUi(scaleKey: String?) {
        val fontPath = launchedGameFont
        val cachedFontId = launchedGameFontId ?: FontAdjustments.peekCachedFontIdForPath(this, fontPath)
        if (cachedFontId != null) {
            launchedGameFontId = cachedFontId
            GameModifierBridge.syncUiScaleToNativeWithFontId(this, scaleKey, fontPath, cachedFontId)
            return
        }
        if (fontIdResolveInFlight) return
        fontIdResolveInFlight = true
        val appCtx = applicationContext
        Thread({
            try {
                val resolved = FontAdjustments.fontIdForPath(appCtx, fontPath)
                if (!isDestroying && launchedGameFont == fontPath) {
                    launchedGameFontId = resolved
                    GameModifierBridge.syncUiScaleToNativeWithFontId(appCtx, scaleKey, fontPath, resolved)
                    runOnUiThread {
                        if (!isFinishing && !isDestroyed) {
                            requestNativeRedrawSafely()
                        }
                    }
                }
            } catch (_: Throwable) {
            } finally {
                fontIdResolveInFlight = false
            }
        }, "AliceHub-FontMd5").apply {
            isDaemon = true
            start()
        }
    }

    fun currentAiTranslateGameKey(): String? =
        AiTranslateConfig.normalizeGameKey(
            launchedInstanceKey ?: effectiveGameRootFile()?.name ?: effectiveSaveDirFile()?.name
        )

    fun currentAiTranslateEffectiveConfig(): AiTranslateConfig.EffectiveConfig =
        AiTranslateConfig.load(this).effectiveForGame(this, currentAiTranslateGameKey())

    fun toggleAiTranslateEnabled(): AiTranslateConfig.EffectiveConfig {
        val key = currentAiTranslateGameKey()
        val cur = AiTranslateConfig.load(this).effectiveForGame(this, key)
        val updated = AiTranslateConfig.updateEnabledForGame(this, key, !cur.enabled)
        ensureAiTranslatorAttached()
        aiTranslatorOverlay?.reloadConfigAndSync()
        return updated.effectiveForGame(this, key)
    }

    fun toggleAiOverlayTransparent(): AiTranslateConfig.EffectiveConfig {
        val key = currentAiTranslateGameKey()
        val cur = AiTranslateConfig.load(this).effectiveForGame(this, key)
        val updated = AiTranslateConfig.updateOverlayTransparent(this, !cur.overlayTransparent)
        ensureAiTranslatorAttached()
        aiTranslatorOverlay?.reloadConfigAndSync()
        return updated.effectiveForGame(this, key)
    }

    fun toggleAiOverlayLocked(): AiTranslateConfig.EffectiveConfig {
        val key = currentAiTranslateGameKey()
        val cur = AiTranslateConfig.load(this).effectiveForGame(this, key)
        val updated = AiTranslateConfig.updateOverlayLocked(this, !cur.overlayLocked)
        ensureAiTranslatorAttached()
        aiTranslatorOverlay?.reloadConfigAndSync()
        return updated.effectiveForGame(this, key)
    }

    fun currentGameAccentColor(): Int {
        val gameDir = effectiveGameRootFile()
        val saveDir = effectiveSaveDirFile()
        val key = "${gameDir?.path.orEmpty()}|${saveDir?.path.orEmpty()}"
        if (cachedAccentKey == key) return cachedAccentColor
        val classifiedId = currentGamepadGameId()
        val resolved = UiKit.resolveGameAccentColor(
            context = this,
            gameId = classifiedId,
            gameDir = gameDir,
            dirName = gameDir?.name ?: saveDir?.name,
            saveDir = saveDir
        )
        cachedAccentColor = resolved
        cachedAccentKey = key
        return resolved
    }

    fun getActiveGamepadProfile(): GamepadProfile = activeGamepadProfile

    fun applyGamepadProfile(profile: GamepadProfile) {
        activeGamepadProfile = profile
        traceEditorReturn("profile.begin")
        GamepadBridge.syncProfileToNative(profile)
        virtualGamepadView?.setProfile(profile)
        traceEditorReturn("profile.end")
        updatePhysicalPadPresence(showToast = false)
    }

    fun toggleVirtualGamepadEnabled(): Boolean {
        val toggled = activeGamepadProfile.copy(
            virtual = activeGamepadProfile.virtual.copy(enabled = !activeGamepadProfile.virtual.enabled)
        )
        val saved = GamepadBridge.saveProfile(
            this,
            toggled,
            currentGamepadProfileKey(),
            activeGamepadProfile.perGameOverride
        )
        applyGamepadProfile(saved)
        return saved.virtual.enabled
    }

    fun updateGamepadSensitivity(cursorSpeedPct: Int, deadzonePct: Int): GamepadProfile {
        val clampedSpeed = cursorSpeedPct.coerceIn(
            GamepadBridge.CURSOR_SPEED_PCT_MIN,
            GamepadBridge.CURSOR_SPEED_PCT_MAX
        )
        val clampedDeadzone = deadzonePct.coerceIn(
            GamepadBridge.DEADZONE_PCT_MIN,
            GamepadBridge.DEADZONE_PCT_MAX
        )
        val updated = activeGamepadProfile.copy(
            physical = activeGamepadProfile.physical.copy(
                cursorSpeedPct = clampedSpeed,
                deadzonePct = clampedDeadzone
            )
        )
        val saved = GamepadBridge.saveProfile(
            this,
            updated,
            currentGamepadProfileKey(),
            activeGamepadProfile.perGameOverride
        )
        applyGamepadProfile(saved)
        return saved
    }

    fun currentGamepadGameId(): String? {
        val rootFile = effectiveGameRootFile()
        val saveFile = effectiveSaveDirFile()
        val key = "${rootFile?.path.orEmpty()}|${saveFile?.path.orEmpty()}"
        if (cachedClassifiedKey == key) return cachedClassifiedGameId
        val name = rootFile?.name ?: saveFile?.name
        val classified = if (name != null) {
            GameCatalog.classifyDirectory(rootFile, name, saveFile, name)
        } else {
            null
        }
        cachedClassifiedGameId = classified
        cachedClassifiedKey = key
        return classified
    }

    fun openGamepadConfigDialog() {
        // Button/layout customization is launcher/settings only; do not open the
        // in-game config dialog or editor from the floating overlay or pad commands.
        GamepadBridge.notifyButtonsAndLayoutEditingBlocked(this)
    }

    private val resumeTraceVersion by lazy {
        @Suppress("DEPRECATION")
        packageManager.getPackageInfo(packageName, 0).versionName
    }

    private fun traceEditorReturn(phase: String) {
        if (!SDLActivity.isResumeTraceActive()) return
        SDLActivity.traceResumeState("game.$phase version=${resumeTraceVersion} " +
            "finishing=$isFinishing pad=${virtualGamepadView?.resumeVisibilityState()}")
    }

    @Suppress("UNUSED_PARAMETER")
    fun openGamepadEditorActivity(initialTab: Int = GamepadEditorActivity.TAB_VIRTUAL) {
        GamepadBridge.notifyButtonsAndLayoutEditingBlocked(this)
    }

    private fun registerControllerListener() {
        if (inputDeviceListener != null) return
        val im = getSystemService(Context.INPUT_SERVICE) as? InputManager ?: return
        val listener = object : InputManager.InputDeviceListener {
            override fun onInputDeviceAdded(deviceId: Int) {
                GamepadBridge.invalidateDeviceCache(deviceId)
                window.decorView.post { updatePhysicalPadPresence(showToast = true) }
            }

            override fun onInputDeviceRemoved(deviceId: Int) {
                GamepadBridge.invalidateDeviceCache(deviceId)
                try {
                    GamepadBridge.nativeSetAndroidControllerKey(deviceId, -1, false)
                } catch (_: Throwable) {
                }
                window.decorView.post { updatePhysicalPadPresence(showToast = false) }
            }

            override fun onInputDeviceChanged(deviceId: Int) {
                GamepadBridge.invalidateDeviceCache(deviceId)
                window.decorView.post { updatePhysicalPadPresence(showToast = false) }
            }
        }
        im.registerInputDeviceListener(listener, Handler(Looper.getMainLooper()))
        inputDeviceListener = listener
        lastReportedConnectedPads = GamepadBridge.queryConnectedControllers(this).size
    }

    private fun unregisterControllerListener() {
        val listener = inputDeviceListener ?: return
        inputDeviceListener = null
        try {
            val im = getSystemService(Context.INPUT_SERVICE) as? InputManager ?: return
            im.unregisterInputDeviceListener(listener)
        } catch (_: Throwable) {
        }
    }

    private fun updatePhysicalPadPresence(showToast: Boolean) {
        val phys = activeGamepadProfile.physical
        val connected = GamepadBridge.queryConnectedControllers(this)
        val effectiveCount = maxOf(connected.size, nativePadCount)
        if (phys.enabled && showToast && effectiveCount > lastReportedConnectedPads && connected.isNotEmpty()) {
            val name = connected.last().name
            val msg = GamepadBridge.tr(
                this,
                "已连接手柄：$name",
                "コントローラ接続：$name",
                "Connected: $name"
            )
            Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()
        }
        lastReportedConnectedPads = effectiveCount
    }

    private fun attachVirtualGamepadOverlays() {
        if (virtualCursorView == null) {
            val cursor = VirtualCursorOverlayView(this)
            virtualCursorView = cursor
            addContentView(
                cursor,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT
                )
            )
        }
        if (virtualGamepadView == null) {
            val pad = VirtualGamepadView(this).apply {
                passthroughTargetProvider = { findGameSurfaceView() }
                setProfile(activeGamepadProfile)
                setCtrlToggleLatched(ctrlSkipLatched)
            }
            virtualGamepadView = pad
            addContentView(
                pad,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT
                )
            )
            updatePhysicalPadPresence(showToast = false)
        }
    }

    fun enterLayoutEditorMode() {
        GamepadBridge.notifyButtonsAndLayoutEditingBlocked(this)
    }

    private fun findGameSurfaceView(): SurfaceView? {
        val root = SDLActivity.getContentView() as? ViewGroup ?: return null
        for (i in 0 until root.childCount) {
            val child = root.getChildAt(i)
            if (child is SurfaceView) return child
        }
        return null
    }

    private data class SavedScreenshotResult(
        val displayName: String,
        val savedToGallery: Boolean,
        val locationLabel: String,
        val contentUri: Uri? = null
    )

    private fun saveCleanScreenshotBitmap(
        appCtx: Context,
        bmp: Bitmap,
        fileName: String
    ): SavedScreenshotResult? {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            try {
                val resolver = appCtx.contentResolver
                val values = ContentValues().apply {
                    put(MediaStore.Images.Media.DISPLAY_NAME, fileName)
                    put(MediaStore.Images.Media.MIME_TYPE, "image/png")
                    put(MediaStore.Images.Media.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/AliceHub")
                    put(MediaStore.Images.Media.IS_PENDING, 1)
                }
                val uri = resolver.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values)
                if (uri != null) {
                    val compressed = try {
                        resolver.openOutputStream(uri)?.use { out ->
                            val ok = bmp.compress(Bitmap.CompressFormat.PNG, 100, out)
                            out.flush()
                            ok
                        } ?: false
                    } catch (_: Throwable) {
                        false
                    }
                    if (compressed) {
                        try {
                            val publish = ContentValues().apply {
                                put(MediaStore.Images.Media.IS_PENDING, 0)
                            }
                            resolver.update(uri, publish, null, null)
                        } catch (_: Throwable) {
                        }
                        return SavedScreenshotResult(
                            displayName = fileName,
                            savedToGallery = true,
                            locationLabel = "Pictures/AliceHub",
                            contentUri = uri
                        )
                    } else {
                        try {
                            resolver.delete(uri, null, null)
                        } catch (_: Throwable) {
                        }
                    }
                }
            } catch (_: Throwable) {
            }
        }

        // API < 29 or fallback if MediaStore insert/write failed: try public Pictures/AliceHub first.
        try {
            @Suppress("DEPRECATION")
            val publicPictures = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_PICTURES)
            if (publicPictures != null) {
                val publicDir = java.io.File(publicPictures, "AliceHub")
                if (publicDir.isDirectory || publicDir.mkdirs()) {
                    val outFile = java.io.File(publicDir, fileName)
                    val ok = java.io.FileOutputStream(outFile).use { fos ->
                        val c = bmp.compress(Bitmap.CompressFormat.PNG, 100, fos)
                        fos.flush()
                        c
                    }
                    if (ok) {
                        try {
                            MediaScannerConnection.scanFile(
                                appCtx,
                                arrayOf(outFile.absolutePath),
                                arrayOf("image/png"),
                                null
                            )
                        } catch (_: Throwable) {
                        }
                        return SavedScreenshotResult(
                            displayName = outFile.name,
                            savedToGallery = true,
                            locationLabel = "Pictures/AliceHub",
                            contentUri = null
                        )
                    }
                }
            }
        } catch (_: Throwable) {
        }

        // Final fallback: app-private pictures/screenshots directory.
        try {
            val fallbackDir = appCtx.getExternalFilesDir(Environment.DIRECTORY_PICTURES)
                ?: java.io.File(appCtx.filesDir, "screenshots")
            if (fallbackDir.isDirectory || fallbackDir.mkdirs()) {
                val outFile = java.io.File(fallbackDir, fileName)
                val ok = java.io.FileOutputStream(outFile).use { fos ->
                    val c = bmp.compress(Bitmap.CompressFormat.PNG, 100, fos)
                    fos.flush()
                    c
                }
                if (ok) {
                    return SavedScreenshotResult(
                        displayName = outFile.name,
                        savedToGallery = false,
                        locationLabel = fallbackDir.name,
                        contentUri = null
                    )
                }
            }
        } catch (_: Throwable) {
        }

        return null
    }

    private fun playScreenshotShutterFlash() {
        if (isFinishing || isDestroyed) return
        val decor = window?.decorView as? ViewGroup ?: return
        val flashView = View(this).apply {
            setBackgroundColor(Color.WHITE)
            alpha = 0.42f
            isClickable = false
            isFocusable = false
            isFocusableInTouchMode = false
            importantForAccessibility = View.IMPORTANT_FOR_ACCESSIBILITY_NO
        }
        decor.addView(
            flashView,
            ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        )
        flashView.animate()
            .alpha(0f)
            .setDuration(180L)
            .setListener(object : AnimatorListenerAdapter() {
                private var removed = false
                private fun cleanup() {
                    if (removed) return
                    removed = true
                    try {
                        (flashView.parent as? ViewGroup)?.removeView(flashView)
                    } catch (_: Throwable) {
                    }
                }
                override fun onAnimationEnd(animation: Animator) = cleanup()
                override fun onAnimationCancel(animation: Animator) = cleanup()
            })
            .start()
    }

    private fun showScreenshotErrorToast(appCtx: Context) {
        Toast.makeText(
            appCtx,
            GamepadBridge.tr(
                appCtx,
                "纯净截图失败，请重试",
                "スクリーンショットの保存に失敗しました",
                "Clean screenshot failed"
            ),
            Toast.LENGTH_SHORT
        ).show()
    }

    fun captureCleanScreenshot() {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            runOnUiThread { captureCleanScreenshot() }
            return
        }
        if (isFinishing || isDestroyed) return
        if (screenshotInFlight) return
        screenshotInFlight = true

        val appCtx = applicationContext
        val surfaceView = findGameSurfaceView() ?: mSurface
        if (surfaceView == null ||
            !surfaceView.holder.surface.isValid ||
            surfaceView.width <= 0 ||
            surfaceView.height <= 0
        ) {
            screenshotInFlight = false
            showScreenshotErrorToast(appCtx)
            return
        }

        val bmp = try {
            Bitmap.createBitmap(surfaceView.width, surfaceView.height, Bitmap.Config.ARGB_8888)
        } catch (_: Throwable) {
            screenshotInFlight = false
            showScreenshotErrorToast(appCtx)
            return
        }

        val handler = Handler(Looper.getMainLooper())
        val gameName = effectiveGameRootFile()?.name
            ?: effectiveSaveDirFile()?.name
            ?: launchedInstanceKey
        val fileName = buildCleanScreenshotFileName(gameName)

        val onCopied = PixelCopy.OnPixelCopyFinishedListener { copyResult ->
            if (copyResult == PixelCopy.SUCCESS) {
                playScreenshotShutterFlash()
                try {
                    screenshotExecutor.execute {
                        try {
                            val result = saveCleanScreenshotBitmap(appCtx, bmp, fileName)
                            handler.post {
                                if (result != null) {
                                    showScreenshotSavedFeedback(appCtx, result)
                                } else {
                                    showScreenshotErrorToast(appCtx)
                                }
                            }
                        } catch (_: Throwable) {
                            handler.post { showScreenshotErrorToast(appCtx) }
                        } finally {
                            bmp.recycle()
                            screenshotInFlight = false
                        }
                    }
                } catch (_: Throwable) {
                    bmp.recycle()
                    screenshotInFlight = false
                    showScreenshotErrorToast(appCtx)
                }
            } else {
                bmp.recycle()
                screenshotInFlight = false
                showScreenshotErrorToast(appCtx)
            }
        }
        try {
            PixelCopy.request(surfaceView, bmp, onCopied, handler)
        } catch (_: Throwable) {
            bmp.recycle()
            screenshotInFlight = false
            showScreenshotErrorToast(appCtx)
        }
    }

    private fun dismissScreenshotBanner() {
        screenshotBannerDismissRunnable?.let { r ->
            screenshotBannerView?.removeCallbacks(r)
        }
        screenshotBannerDismissRunnable = null
        screenshotBannerView?.let { v ->
            try {
                (v.parent as? ViewGroup)?.removeView(v)
            } catch (_: Throwable) {
            }
        }
        screenshotBannerView = null
    }

    private fun openScreenshotInGallery(contentUri: Uri?) {
        try {
            val intent = Intent(Intent.ACTION_VIEW).apply {
                if (contentUri != null) {
                    setDataAndType(contentUri, "image/png")
                    addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                } else {
                    setDataAndType(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, "image/*")
                }
            }
            startActivity(intent)
        } catch (_: Throwable) {
            try {
                startActivity(Intent(Intent.ACTION_VIEW, MediaStore.Images.Media.EXTERNAL_CONTENT_URI))
            } catch (_: Throwable) {
            }
        }
    }

    private fun showScreenshotSavedFeedback(appCtx: Context, result: SavedScreenshotResult) {
        val msg = formatCleanScreenshotSavedMessage(
            appCtx,
            result.displayName,
            result.savedToGallery,
            result.locationLabel
        )
        val decor = if (!isFinishing && !isDestroyed) window?.decorView as? ViewGroup else null
        if (decor == null || !result.savedToGallery) {
            Toast.makeText(appCtx, msg, Toast.LENGTH_SHORT).show()
            return
        }
        dismissScreenshotBanner()
        val density = resources.displayMetrics.density
        fun dp(v: Int): Int = (v * density).roundToInt()

        val pill = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            isFocusable = false
            isFocusableInTouchMode = false
            setPadding(dp(14), dp(9), dp(10), dp(9))
            background = GradientDrawable().apply {
                setColor(Color.argb(220, 20, 22, 26))
                cornerRadius = dp(14).toFloat()
                setStroke(dp(1), Color.argb(56, 255, 255, 255))
            }
            elevation = dp(6).toFloat()
        }
        val label = TextView(this).apply {
            text = msg
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            maxLines = 2
            maxWidth = (resources.displayMetrics.widthPixels * 0.65f).roundToInt().coerceAtLeast(dp(140))
            ellipsize = android.text.TextUtils.TruncateAt.MIDDLE
            isFocusable = false
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT,
                1f
            ).apply {
                marginEnd = dp(10)
            }
        }
        val galleryBtn = TextView(this).apply {
            text = GamepadBridge.tr(appCtx, "查看相册", "アルバム", "Gallery")
            setTextColor(Color.WHITE)
            setTypeface(typeface, Typeface.BOLD)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            setPadding(dp(10), dp(6), dp(10), dp(6))
            isFocusable = false
            isFocusableInTouchMode = false
            background = GradientDrawable().apply {
                setColor(Color.argb(72, 255, 255, 255))
                cornerRadius = dp(8).toFloat()
            }
            setOnClickListener {
                dismissScreenshotBanner()
                openScreenshotInGallery(result.contentUri)
            }
        }
        pill.addView(label)
        pill.addView(galleryBtn)

        val lp = FrameLayout.LayoutParams(
            ViewGroup.LayoutParams.WRAP_CONTENT,
            ViewGroup.LayoutParams.WRAP_CONTENT,
            Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL
        ).apply {
            bottomMargin = dp(24)
            marginStart = dp(20)
            marginEnd = dp(20)
        }
        decor.addView(pill, lp)
        screenshotBannerView = pill
        val dismiss = Runnable { dismissScreenshotBanner() }
        screenshotBannerDismissRunnable = dismiss
        pill.postDelayed(dismiss, 3600L)
    }

    fun triggerQuickSaveShortcut(isLoad: Boolean, slot: Int = QUICK_SAVE_DEFAULT_SLOT) {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            runOnUiThread { triggerQuickSaveShortcut(isLoad, slot) }
            return
        }
        if (isFinishing || isDestroyed) return
        val appCtx = applicationContext
        if (isSystem3xGame() || isLegacySystem3Game) {
            val unsupported = GameModifierBridge.QuickSaveOpResult(false, slot, 0L, null, "unsupported")
            Toast.makeText(
                appCtx,
                formatQuickSaveShortcutToast(appCtx, isLoad, unsupported),
                Toast.LENGTH_SHORT
            ).show()
            return
        }
        if (quickSaveInFlight) return
        quickSaveInFlight = true
        try {
            quickSaveExecutor.execute {
                val res = try {
                    if (isLoad) GameModifierBridge.quickLoad(slot) else GameModifierBridge.quickSave(slot)
                } catch (_: Throwable) {
                    GameModifierBridge.QuickSaveOpResult(false, slot, 0L, null, "jni_error")
                }
                runOnUiThread {
                    quickSaveInFlight = false
                    if (!isDestroyed) {
                        Toast.makeText(
                            appCtx,
                            formatQuickSaveShortcutToast(appCtx, isLoad, res),
                            Toast.LENGTH_SHORT
                        ).show()
                    }
                }
            }
        } catch (_: Throwable) {
            quickSaveInFlight = false
        }
    }

    private fun registerModernBackCallback() {
        if (Build.VERSION.SDK_INT >= 33 && backInvokedCallback == null) {
            val cb = OnBackInvokedCallback {
                handleGameBackPressed()
            }
            onBackInvokedDispatcher.registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT,
                cb
            )
            backInvokedCallback = cb
        }
    }

    private fun unregisterModernBackCallback() {
        if (Build.VERSION.SDK_INT >= 33) {
            val cb = backInvokedCallback as? OnBackInvokedCallback ?: return
            try {
                onBackInvokedDispatcher.unregisterOnBackInvokedCallback(cb)
            } catch (_: Throwable) {
            }
            backInvokedCallback = null
        }
    }

    private fun ensureDeveloperHudAttached(devCfg: DeveloperConfig.Config = launchConfig) {
        if (isFinishing || isDestroyed) return
        if (!devCfg.showPerfHud && !devCfg.showTouchDebug) return
        if (developerDebugHud == null) {
            val engineLabel = when {
                isLegacySystem3Game -> "Sys1-3"
                isSystem3xGame() -> "Sys3.5"
                else -> "Sys4"
            }
            developerDebugHud = DeveloperDebugHud(this, engineLabel, devCfg).also {
                it.attach()
                if (!isActivityResumed) it.onPause()
            }
        }
    }

    override fun dispatchTouchEvent(ev: MotionEvent?): Boolean {
        if (ev?.actionMasked == MotionEvent.ACTION_CANCEL) {
            lastTouchCancelledUptimeMs = SystemClock.uptimeMillis()
        }
        developerDebugHud?.observeTouch(ev)
        return super.dispatchTouchEvent(ev)
    }

    private fun ensureAiTranslatorAttached() {
        if (isFinishing || isDestroyed) return
        if (aiTranslatorOverlay == null) {
            aiTranslatorOverlay = FloatingTranslatorOverlay(this).also { it.attach(isActivityResumed) }
        } else {
            aiTranslatorOverlay?.reloadConfigAndSync()
        }
    }

    private fun ensureOverlaysAttached() {
        if (isFinishing || isDestroyed) return
        attachVirtualGamepadOverlays()
        if (ctrlOverlayContainer == null) {
            attachCtrlOverlay()
        }
        ensureScreenshotOverlayAttached()
        if (modifierOverlay == null) {
            modifierOverlay = FloatingModifierOverlay(this).also { it.attach() }
        }
        ensureDeveloperHudAttached()
        ensureAiTranslatorAttached()
    }

    private fun ensureScreenshotOverlayAttached() {
        if (isFinishing || isDestroyed) return
        if (screenshotOverlayContainer == null) {
            attachScreenshotOverlay()
        } else {
            syncScreenshotOverlayVisibility()
        }
    }

    private fun applyScreenshotOverlayPosition() {
        val container = screenshotOverlayContainer ?: return
        val btn = screenshotOverlayBtn ?: return
        if (screenshotOverlayDragging) return
        val btnSizePx = dp(44)
        val parentW = container.width.takeIf { it > 0 } ?: resources.displayMetrics.widthPixels
        val parentH = container.height.takeIf { it > 0 } ?: resources.displayMetrics.heightPixels
        val btnW = btn.width.takeIf { it > 0 } ?: btnSizePx
        val btnH = btn.height.takeIf { it > 0 } ?: btnSizePx
        val maxLeft = (parentW - btnW).coerceAtLeast(0)
        val maxTop = (parentH - btnH).coerceAtLeast(0)
        val pos = GameModifierBridge.getScreenshotOverlayPosition(this, currentUiScaleGameKey())
        val targetLeft: Int
        val targetTop: Int
        if (GameModifierBridge.hasCustomScreenshotOverlayPosition(pos)) {
            targetLeft = (pos.first * maxLeft).roundToInt().coerceIn(0, maxLeft)
            targetTop = (pos.second * maxTop).roundToInt().coerceIn(0, maxTop)
        } else {
            // Default upper-right anchor, safely clear of top-left modifier ball and Ctrl pill.
            targetLeft = (parentW - btnW - dp(16)).coerceIn(0, maxLeft)
            targetTop = dp(16).coerceIn(0, maxTop)
        }
        val lp = btn.layoutParams as FrameLayout.LayoutParams
        if (lp.leftMargin != targetLeft || lp.topMargin != targetTop) {
            lp.leftMargin = targetLeft
            lp.topMargin = targetTop
            btn.layoutParams = lp
        }
    }

    private fun attachScreenshotOverlay() {
        val container = FrameLayout(this).apply {
            layoutParams = FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
            isClickable = false
            isFocusable = false
        }
        val btnSizePx = dp(44)
        val iconPadPx = dp(11)
        val touchSlop = ViewConfiguration.get(this).scaledTouchSlop
        val enabled = GameModifierBridge.isScreenshotOverlayEnabled(this, currentUiScaleGameKey())

        val btn = ImageView(this).apply {
            setImageResource(R.drawable.ic_camera)
            scaleType = ImageView.ScaleType.FIT_CENTER
            setPadding(iconPadPx, iconPadPx, iconPadPx, iconPadPx)
            background = GradientDrawable().apply {
                shape = GradientDrawable.OVAL
                setColor(0x8C000000.toInt())
                setStroke(dp(1).coerceAtLeast(1), 0x66FFFFFF)
            }
            alpha = 0.85f
            contentDescription = GamepadBridge.tr(
                this@XSystem4Activity,
                "一键纯净截图",
                "ワンタップクリーンショット",
                "One-Tap Clean Screenshot"
            )
            visibility = if (enabled) View.VISIBLE else View.GONE
            layoutParams = FrameLayout.LayoutParams(
                btnSizePx,
                btnSizePx,
                Gravity.TOP or Gravity.START
            )
        }

        var downRawX = 0f
        var downRawY = 0f
        var startLeft = 0
        var startTop = 0

        btn.setOnTouchListener { v, event ->
            val params = v.layoutParams as FrameLayout.LayoutParams
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downRawX = event.rawX
                    downRawY = event.rawY
                    startLeft = params.leftMargin
                    startTop = params.topMargin
                    screenshotOverlayDragging = false
                    v.animate().cancel()
                    v.animate().scaleX(0.90f).scaleY(0.90f).alpha(1.0f).setDuration(80L).start()
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    val dx = event.rawX - downRawX
                    val dy = event.rawY - downRawY
                    if (!screenshotOverlayDragging && (abs(dx) > touchSlop || abs(dy) > touchSlop)) {
                        screenshotOverlayDragging = true
                    }
                    if (screenshotOverlayDragging) {
                        val parentW = container.width.takeIf { it > 0 } ?: resources.displayMetrics.widthPixels
                        val parentH = container.height.takeIf { it > 0 } ?: resources.displayMetrics.heightPixels
                        val btnW = v.width.takeIf { it > 0 } ?: btnSizePx
                        val btnH = v.height.takeIf { it > 0 } ?: btnSizePx
                        val targetLeft = (startLeft + dx.roundToInt()).coerceIn(0, (parentW - btnW).coerceAtLeast(0))
                        val targetTop = (startTop + dy.roundToInt()).coerceIn(0, (parentH - btnH).coerceAtLeast(0))
                        v.translationX = (targetLeft - startLeft).toFloat()
                        v.translationY = (targetTop - startTop).toFloat()
                    }
                    true
                }
                MotionEvent.ACTION_UP -> {
                    val wasDragging = screenshotOverlayDragging
                    screenshotOverlayDragging = false
                    v.animate().cancel()
                    if (!wasDragging) {
                        v.animate()
                            .scaleX(1.06f)
                            .scaleY(1.06f)
                            .alpha(0.85f)
                            .setDuration(70L)
                            .withEndAction {
                                v.animate().scaleX(1.0f).scaleY(1.0f).setDuration(90L).start()
                            }
                            .start()
                        captureCleanScreenshot()
                    } else {
                        v.animate().scaleX(1.0f).scaleY(1.0f).alpha(0.85f).setDuration(100L).start()
                        val parentW = container.width.takeIf { it > 0 } ?: resources.displayMetrics.widthPixels
                        val parentH = container.height.takeIf { it > 0 } ?: resources.displayMetrics.heightPixels
                        val btnW = v.width.takeIf { it > 0 } ?: btnSizePx
                        val btnH = v.height.takeIf { it > 0 } ?: btnSizePx
                        val maxLeft = (parentW - btnW).coerceAtLeast(0)
                        val maxTop = (parentH - btnH).coerceAtLeast(0)
                        val finalLeft = (startLeft + v.translationX.roundToInt()).coerceIn(0, maxLeft)
                        val finalTop = (startTop + v.translationY.roundToInt()).coerceIn(0, maxTop)
                        params.leftMargin = finalLeft
                        params.topMargin = finalTop
                        v.translationX = 0f
                        v.translationY = 0f
                        v.layoutParams = params
                        val nx = if (maxLeft > 0) (finalLeft.toFloat() / maxLeft.toFloat()).coerceIn(0f, 1f) else 0f
                        val ny = if (maxTop > 0) (finalTop.toFloat() / maxTop.toFloat()).coerceIn(0f, 1f) else 0f
                        GameModifierBridge.setScreenshotOverlayPosition(
                            this@XSystem4Activity,
                            currentUiScaleGameKey(),
                            nx,
                            ny
                        )
                        lastSyncedConfigSeq = GameModifierBridge.getConfigSeq(this@XSystem4Activity)
                    }
                    true
                }
                MotionEvent.ACTION_CANCEL -> {
                    screenshotOverlayDragging = false
                    v.animate().cancel()
                    v.animate().scaleX(1.0f).scaleY(1.0f).alpha(0.85f).setDuration(100L).start()
                    v.translationX = 0f
                    v.translationY = 0f
                    true
                }
                else -> false
            }
        }

        container.addOnLayoutChangeListener { _, left, top, right, bottom, _, _, _, _ ->
            val w = right - left
            val h = bottom - top
            if (w > 0 && h > 0 && (w != screenshotOverlayLastLayoutW || h != screenshotOverlayLastLayoutH)) {
                screenshotOverlayLastLayoutW = w
                screenshotOverlayLastLayoutH = h
                container.post { applyScreenshotOverlayPosition() }
            }
        }

        screenshotOverlayContainer = container
        screenshotOverlayBtn = btn
        screenshotOverlayLastLayoutW = 0
        screenshotOverlayLastLayoutH = 0
        applyScreenshotOverlayPosition()
        container.addView(btn)
        addContentView(
            container,
            FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        )
    }

    fun setScreenshotOverlayVisible(enabled: Boolean) {
        if (isFinishing || isDestroyed) return
        if (enabled && screenshotOverlayContainer == null) {
            ensureScreenshotOverlayAttached()
        }
        screenshotOverlayBtn?.visibility = if (enabled) View.VISIBLE else View.GONE
        if (enabled) {
            applyScreenshotOverlayPosition()
        }
        lastSyncedConfigSeq = GameModifierBridge.getConfigSeq(this)
    }

    private fun syncScreenshotOverlayVisibility() {
        val enabled = GameModifierBridge.isScreenshotOverlayEnabled(this, currentUiScaleGameKey())
        if (enabled && screenshotOverlayContainer == null) {
            ensureScreenshotOverlayAttached()
        }
        screenshotOverlayBtn?.visibility = if (enabled) View.VISIBLE else View.GONE
        if (enabled) {
            applyScreenshotOverlayPosition()
        }
    }

    private fun attachCtrlOverlay() {
        val container = FrameLayout(this).apply {
            layoutParams = FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
            isClickable = false
            isFocusable = false
        }
        val pill = TextView(this).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_DIP, 13f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            setPadding(dp(12), dp(6), dp(12), dp(6))
            visibility = if (GameModifierBridge.isCtrlOverlayVisible(this@XSystem4Activity)) View.VISIBLE else View.GONE
        }
        val lp = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.WRAP_CONTENT,
            dp(36),
            Gravity.TOP or Gravity.START
        ).apply {
            leftMargin = dp(64)
            topMargin = dp(14)
        }
        pill.layoutParams = lp

        var downRawX = 0f
        var downRawY = 0f
        var startLeft = 0
        var startTop = 0
        var dragging = false

        pill.setOnTouchListener { v, event ->
            val params = v.layoutParams as FrameLayout.LayoutParams
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downRawX = event.rawX
                    downRawY = event.rawY
                    startLeft = params.leftMargin
                    startTop = params.topMargin
                    dragging = false
                    v.alpha = 1.0f
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    val dx = (event.rawX - downRawX).toInt()
                    val dy = (event.rawY - downRawY).toInt()
                    if (abs(dx) > dp(6) || abs(dy) > dp(6)) {
                        dragging = true
                    }
                    if (dragging) {
                        val parentW = container.width.takeIf { it > 0 } ?: resources.displayMetrics.widthPixels
                        val parentH = container.height.takeIf { it > 0 } ?: resources.displayMetrics.heightPixels
                        val targetLeft = (startLeft + dx).coerceIn(0, (parentW - v.width).coerceAtLeast(0))
                        val targetTop = (startTop + dy).coerceIn(0, (parentH - v.height).coerceAtLeast(0))
                        v.translationX = (targetLeft - startLeft).toFloat()
                        v.translationY = (targetTop - startTop).toFloat()
                    }
                    true
                }
                MotionEvent.ACTION_UP -> {
                    if (!dragging) {
                        setCtrlSkipLatched(!ctrlSkipLatched)
                    } else {
                        params.leftMargin = startLeft + v.translationX.toInt()
                        params.topMargin = startTop + v.translationY.toInt()
                        v.translationX = 0f
                        v.translationY = 0f
                        v.layoutParams = params
                        updateCtrlPillAppearance()
                    }
                    true
                }
                MotionEvent.ACTION_CANCEL -> {
                    v.translationX = 0f
                    v.translationY = 0f
                    updateCtrlPillAppearance()
                    true
                }
                else -> false
            }
        }

        ctrlOverlayContainer = container
        ctrlPill = pill
        updateCtrlPillAppearance()
        container.addView(pill)
        addContentView(
            container,
            FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        )
    }

    private fun updateCtrlPillAppearance() {
        val pill = ctrlPill ?: return
        if (ctrlSkipLatched) {
            pill.text = "⏩ Ctrl ON"
            pill.setTextColor(0xFFE8FFF0.toInt())
            pill.background = GradientDrawable().apply {
                cornerRadius = dp(18).toFloat()
                setColor(0xCC1B6E3D.toInt())
                setStroke(dp(1), 0xAA7CFC9A.toInt())
            }
            pill.alpha = 0.95f
        } else {
            pill.text = "⏩ Ctrl"
            pill.setTextColor(Color.WHITE)
            pill.background = GradientDrawable().apply {
                cornerRadius = dp(18).toFloat()
                setColor(0x88000000.toInt())
                setStroke(dp(1), 0x55FFFFFF)
            }
            pill.alpha = 0.8f
        }
    }

    fun setCtrlSkipLatched(latched: Boolean) {
        ctrlSkipLatched = latched
        try {
            GameModifierBridge.nativeSetCtrlSkip(latched)
        } catch (_: Throwable) {
        }
        virtualGamepadView?.setCtrlToggleLatched(latched)
        updateCtrlPillAppearance()
    }

    fun isCtrlOverlayCurrentlyVisible(): Boolean {
        if (!GameModifierBridge.isCtrlOverlayEnabled(this)) return false
        val pill = ctrlPill
        return if (pill != null) pill.visibility == View.VISIBLE else GameModifierBridge.isCtrlOverlayVisible(this)
    }

    fun setCtrlOverlayVisible(visible: Boolean) {
        val effectiveVisible = visible && GameModifierBridge.isCtrlOverlayEnabled(this)
        ensureOverlaysAttached()
        if (!effectiveVisible) {
            setCtrlSkipLatched(false)
        }
        ctrlPill?.visibility = if (effectiveVisible) View.VISIBLE else View.GONE
        GameModifierBridge.setCtrlOverlayVisible(this, effectiveVisible)
        lastSyncedConfigSeq = GameModifierBridge.getConfigSeq(this)
    }

    fun toggleCtrlOverlay(): Boolean {
        if (!GameModifierBridge.isCtrlOverlayEnabled(this)) {
            setCtrlOverlayVisible(false)
            return false
        }
        val next = !isCtrlOverlayCurrentlyVisible()
        setCtrlOverlayVisible(next)
        return next
    }

    private fun syncOverlayPreferences() {
        val ctrlVisible = GameModifierBridge.isCtrlOverlayEnabled(this) &&
            GameModifierBridge.isCtrlOverlayVisible(this)
        if (!ctrlVisible) {
            setCtrlSkipLatched(false)
        }
        ctrlPill?.visibility = if (ctrlVisible) View.VISIBLE else View.GONE
        syncScreenshotOverlayVisibility()
        modifierOverlay?.syncVisibility()
    }

    private fun resetMovieSkipOverlay() {
        virtualGamepadView?.setHiddenByMovie(false)
    }

    private fun updateMovieSkipOverlay(stateParam: Int) {
        if (isFinishing || isDestroyed) return
        val state = stateParam and 0xFF
        val active = state != MOVIE_SKIP_UI_HIDDEN
        virtualGamepadView?.setHiddenByMovie(active)
        if (active) {
            virtualCursorView?.hide()
        }
    }

    override fun onNewIntent(intent: Intent) {
        traceEditorReturn("onNewIntent.begin")
        super.onNewIntent(intent)
        modifierOverlay?.cancelPendingForceExit()
        val incomingRoot = intent.getStringExtra(EXTRA_GAME_ROOT)?.takeIf { it.isNotBlank() }
        val activeRoot = launchedGameRoot
        if (incomingRoot != null && activeRoot != null && incomingRoot == activeRoot) {
            setIntent(intent)
        } else if (incomingRoot != null && activeRoot != null && incomingRoot != activeRoot) {
            android.util.Log.w(
                "XSystem4Activity",
                "Ignoring mismatched EXTRA_GAME_ROOT in onNewIntent while VM is active"
            )
            return
        }
        aiTranslatorOverlay?.reloadConfigAndSync()
        if (isLegacySystem3Game) {
            try {
                reloadUpscalingFromConfig()
            } catch (_: Throwable) {
            }
            try {
                val curSeq = GameModifierBridge.getConfigSeq(this)
                if (curSeq != lastSyncedConfigSeq) {
                    syncAllLocksToNative()
                    modifierOverlay?.syncVisibility()
                    syncScreenshotOverlayVisibility()
                    lastSyncedConfigSeq = curSeq
                }
            } catch (_: Throwable) {
            }
            return
        }
        if (intent.hasExtra(EXTRA_GAME_FONT)) {
            val incomingFont = intent.getStringExtra(EXTRA_GAME_FONT)?.takeIf { it.isNotBlank() }
            if (incomingFont != launchedGameFont) {
                // The VM already loaded its font faces; only a restart can switch them.
                Toast.makeText(this, R.string.font_settings_restart_hint, Toast.LENGTH_LONG).show()
            }
        }
        try {
            reloadUpscalingFromConfig()
        } catch (_: Throwable) {
        }
        try {
            GameModifierBridge.syncNativeConfigPath(this)
            val scaleKey = currentUiScaleGameKey()
            val curSeq = GameModifierBridge.getConfigSeq(this)
            // Always re-sync per-font adjustments (stored in font_adjustments.json) so changes
            // made in FontSettingsActivity while :game is alive apply immediately on return.
            syncUiScaleToNativeWithoutBlockingUi(scaleKey)
            if (curSeq != lastSyncedConfigSeq) {
                GameModifierBridge.syncGameSpeedToNative(this, scaleKey)
                GameModifierBridge.syncAudioMixerToNative(this, scaleKey)
                syncAllLocksToNative()
                syncOverlayPreferences()
                modifierOverlay?.refreshSpeedBadge()
                lastSyncedConfigSeq = curSeq
            }
            virtualGamepadView?.reloadAbxyLayout()
            applyGamepadProfile(GamepadBridge.loadProfile(this, currentGamepadProfileKey()))
            requestNativeRedrawSafely()
        } catch (_: Throwable) {
        }
    }

    private fun releaseActiveInputs() {
        releaseActiveInputsInternal(
            isLegacySystem3 = isLegacySystem3Game,
            clearCtrlSkip = { setCtrlSkipLatched(false) },
            releaseVirtualGamepad = { virtualGamepadView?.releaseAllInputs() },
            clearNativeVirtualInputs = { GamepadBridge.nativeClearVirtualInputs() },
            clearNativeControllerKeys = { GamepadBridge.nativeSetAndroidControllerKey(-1, -1, false) }
        )
    }

    override fun onPause() {
        traceEditorReturn("onPause.begin")
        isActivityResumed = false
        developerDebugHud?.onPause()
        aiTranslatorOverlay?.onActivityPause()
        releaseActiveInputs()
        resetMovieSkipOverlay()
        if (!isLegacySystem3Game && isSystem3xGame()) {
            xsystem35Midi.onActivityPause()
        }
        if (launchedGameRoot != null && !isLegacySystem3Game) {
            val localSeq = maxOf(lastSyncedConfigSeq, GameModifierBridge.getLastWrittenConfigSeq())
            lastSyncedConfigSeq = if (isSystem3xGame()) {
                val s35Gid = currentSystem35ModifierId()
                when {
                    s35Gid != null -> GameModifierBridge.syncGenericS35LockMaskFromNative(this, s35Gid, localSeq)
                    isEscalayerGame() -> GameModifierBridge.syncEscLockMaskFromNative(this, localSeq)
                    else -> localSeq
                }
            } else {
                GameModifierBridge.syncLockMaskFromNative(this, localSeq)
            }
        }
        if (!isDestroying && !isFinishing) {
            launchedSaveDir?.takeIf { it.isNotBlank() }?.let { dirPath ->
                WebDavSaveSync.triggerBackgroundUploadAsync(this, java.io.File(dirPath))
            }
        }
        super.onPause()
        traceEditorReturn("onPause.end")
    }

    override fun onResume() {
        traceEditorReturn("onResume.begin")
        super.onResume()
        // Re-read the cross-process setting every time so a change made in the hub or the
        // in-game menu takes effect immediately when returning to the game.
        try {
            val enabled = GameScreenOn.isEnabled(this)
            GameScreenOn.apply(window, enabled)
            // On recent Android releases the first onResume can run before the window is
            // focused. Re-apply after it is attached so the setting is honored from launch,
            // not only after the user toggles it or unlocks the screen.
            window.decorView.post {
                if (!isFinishing && !isDestroyed) {
                    GameScreenOn.apply(window, enabled)
                }
            }
        } catch (_: Throwable) {
        }
        isActivityResumed = true
        developerDebugHud?.onResume()
        aiTranslatorOverlay?.onActivityResume()
        if (isLegacySystem3Game) {
            try {
                reloadUpscalingFromConfig()
            } catch (_: Throwable) {
            }
            try {
                val curSeq = GameModifierBridge.getConfigSeq(this)
                if (curSeq != lastSyncedConfigSeq) {
                    syncAllLocksToNative()
                    modifierOverlay?.syncVisibility()
                    syncScreenshotOverlayVisibility()
                    lastSyncedConfigSeq = curSeq
                }
            } catch (_: Throwable) {
            }
            return
        }
        if (isSystem3xGame()) {
            xsystem35Midi.onActivityResume()
        }
        try {
            reloadUpscalingFromConfig()
        } catch (_: Throwable) {
        }
        try {
            GameModifierBridge.syncNativeConfigPath(this)
            val scaleKey = currentUiScaleGameKey()
            val curSeq = GameModifierBridge.getConfigSeq(this)
            // Always re-sync per-font adjustments (stored in font_adjustments.json) so changes
            // made in FontSettingsActivity while :game is alive apply immediately on resume.
            syncUiScaleToNativeWithoutBlockingUi(scaleKey)
            if (curSeq != lastSyncedConfigSeq) {
                GameModifierBridge.syncGameSpeedToNative(this, scaleKey)
                GameModifierBridge.syncAudioMixerToNative(this, scaleKey)
                syncAllLocksToNative()
                syncOverlayPreferences()
                modifierOverlay?.refreshSpeedBadge()
                lastSyncedConfigSeq = curSeq
            }
            virtualGamepadView?.reloadAbxyLayout()
            applyGamepadProfile(GamepadBridge.loadProfile(this, currentGamepadProfileKey()))
            requestNativeRedrawSafely()
        } catch (_: Throwable) {
        }
    }

    private fun handleGameBackPressed() {
        setCtrlSkipLatched(false)
        if (activeMessageBoxDialog?.isShowing == true) {
            return
        }
        val now = SystemClock.uptimeMillis()
        if (now - lastBackDispatchMs < 350L) {
            return
        }
        lastBackDispatchMs = now
        SDLActivity.nativeSendQuit()
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (isLegacySystem3Game) return super.dispatchKeyEvent(event)
        if (activeGamepadProfile.physical.enabled && GamepadBridge.isGamepadKeyEvent(event)) {
            val isDown = event.action == KeyEvent.ACTION_DOWN
            val isUp = event.action == KeyEvent.ACTION_UP
            val mappedCode = if (event.keyCode == KeyEvent.KEYCODE_BACK) {
                KeyEvent.KEYCODE_BUTTON_B
            } else {
                event.keyCode
            }
            if ((isDown && event.repeatCount == 0) || isUp) {
                try {
                    GamepadBridge.nativeSetAndroidControllerKey(event.deviceId, mappedCode, isDown)
                } catch (_: Throwable) {
                }
            }
            if (event.keyCode == KeyEvent.KEYCODE_BACK ||
                GamepadBridge.androidKeyCodeToPadSlot(mappedCode) != null
            ) {
                return true
            }
        }
        return super.dispatchKeyEvent(event)
    }

    private fun restoreWindowAndFrameRate(reapplyStyle: Boolean) {
        if (isFinishing || isDestroyed || !hasWindowFocus()) {
            return
        }
        if (reapplyStyle) {
            try {
                applyImmersiveFullscreen()
            } catch (_: Throwable) {
            }
        }
        mSurface?.reapplyPreferredFrameRate()
        mSurface?.ensureNativeSurfaceAttached()
        requestNativeRedrawSafely()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (!hasFocus) {
            releaseActiveInputs()
            return
        }
        if (!isFinishing && !isDestroyed) {
            // Re-apply after focus is granted (including after unlocking the screen), and
            // once more after the focus pass has rebuilt the window/frame-rate attributes.
            val enabled = GameScreenOn.isEnabled(this)
            GameScreenOn.apply(window, enabled)
            restoreWindowAndFrameRate(reapplyStyle = true)
            window.decorView.post {
                restoreWindowAndFrameRate(reapplyStyle = false)
                if (!isFinishing && !isDestroyed) {
                    GameScreenOn.apply(window, enabled)
                }
            }
        }
    }

    override fun dispatchGenericMotionEvent(ev: MotionEvent): Boolean {
        if (isLegacySystem3Game) return super.dispatchGenericMotionEvent(ev)
        if (activeGamepadProfile.physical.enabled) {
            val axes = motionAxesScratch
            if (GamepadBridge.extractMotionAxesInto(ev, axes)) {
                try {
                    GamepadBridge.nativeSetAndroidControllerMotion(
                        ev.deviceId,
                        axes[0], axes[1], axes[2], axes[3],
                        axes[4], axes[5], axes[6], axes[7]
                    )
                } catch (_: Throwable) {
                }
            }
        }
        return super.dispatchGenericMotionEvent(ev)
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        if (keyCode == KeyEvent.KEYCODE_BACK &&
            activeGamepadProfile.physical.enabled &&
            GamepadBridge.isGamepadKeyEvent(event)
        ) {
            return true
        }
        if (keyCode == KeyEvent.KEYCODE_BACK &&
            (event.source and InputDevice.SOURCE_MOUSE) != InputDevice.SOURCE_MOUSE &&
            !GamepadBridge.isGamepadKeyEvent(event)
        ) {
            if (event.repeatCount == 0) {
                backHandledInCurrentGesture = false
            }
            event.startTracking()
            return true
        }
        return super.onKeyDown(keyCode, event)
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean {
        if (keyCode == KeyEvent.KEYCODE_BACK &&
            activeGamepadProfile.physical.enabled &&
            GamepadBridge.isGamepadKeyEvent(event)
        ) {
            return true
        }
        if (keyCode == KeyEvent.KEYCODE_BACK &&
            (event.source and InputDevice.SOURCE_MOUSE) != InputDevice.SOURCE_MOUSE &&
            !GamepadBridge.isGamepadKeyEvent(event)
        ) {
            if (!event.isCanceled && !backHandledInCurrentGesture) {
                backHandledInCurrentGesture = true
                handleGameBackPressed()
            }
            return true
        }
        return super.onKeyUp(keyCode, event)
    }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        backHandledInCurrentGesture = true
        handleGameBackPressed()
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        if (requestCode == REQ_GAMEPAD_EDITOR) {
            traceEditorReturn("editor.result=$resultCode")
            try {
                applyGamepadProfile(GamepadBridge.loadProfile(this, currentGamepadProfileKey()))
                requestNativeRedrawSafely()
            } catch (_: Throwable) {
            }
            return
        }
        if (ErrorReportKit.handleActivityResult(this, requestCode, resultCode, data)) {
            return
        }
        super.onActivityResult(requestCode, resultCode, data)
    }

    private fun finishMessageBoxWait() {
        synchronized(messageboxSelection) {
            messageboxDone = true
            @Suppress("PLATFORM_CLASS_MAPPED_TO_KOTLIN")
            (messageboxSelection as Object).notifyAll()
        }
    }

    override fun messageboxShowMessageBox(
        flags: Int,
        title: String?,
        message: String?,
        buttonFlags: IntArray,
        buttonIds: IntArray,
        buttonTexts: Array<String?>,
        colors: IntArray?
    ): Int {
        if ((buttonFlags.size != buttonIds.size) && (buttonIds.size != buttonTexts.size)) {
            finishMessageBoxWait()
            return -1
        }
        synchronized(messageboxSelection) {
            if (isDestroying || isFinishing || isDestroyed) {
                messageboxDone = true
                return -1
            }
            messageboxSelection[0] = -1
            messageboxDone = false
        }
        val args = Bundle().apply {
            putInt("flags", flags)
            putString("title", title)
            putString("message", message)
            putIntArray("buttonFlags", buttonFlags)
            putIntArray("buttonIds", buttonIds)
            putStringArray("buttonTexts", buttonTexts)
            putIntArray("colors", colors)
        }
        runOnUiThread {
            try {
                messageboxCreateAndShow(args)
            } catch (t: Throwable) {
                Log.w("XSystem4Activity", "messageboxCreateAndShow failed", t)
                activeMessageBoxDialog = null
                finishMessageBoxWait()
            }
        }
        synchronized(messageboxSelection) {
            while (!messageboxDone && !isDestroying && !isFinishing && !isDestroyed) {
                try {
                    @Suppress("PLATFORM_CLASS_MAPPED_TO_KOTLIN")
                    (messageboxSelection as Object).wait()
                } catch (_: InterruptedException) {
                    Thread.currentThread().interrupt()
                    return -1
                }
            }
            return if (isDestroying || isFinishing || isDestroyed) -1 else messageboxSelection[0]
        }
    }

    override fun messageboxCreateAndShow(args: Bundle) {
        if (isDestroying || isFinishing || isDestroyed) {
            finishMessageBoxWait()
            return
        }
        activeMessageBoxDialog?.let { prev ->
            if (!isDestroyed && prev.isShowing) {
                try {
                    prev.dismiss()
                } catch (_: Throwable) {
                }
            }
        }
        activeMessageBoxDialog = null

        val uiCtx = AppSettings.wrapDialogContext(this)
        val flags = args.getInt("flags", 0)
        val rawTitle = args.getString("title").orEmpty()
        val rawMessage = args.getString("message").orEmpty()
        val buttonFlags = args.getIntArray("buttonFlags") ?: IntArray(0)
        val buttonIds = args.getIntArray("buttonIds") ?: IntArray(0)
        val buttonTexts = args.getStringArray("buttonTexts") ?: emptyArray()

        val isSentinelQuit = rawTitle == SENTINEL_ALICEHUB_QUIT
        val isSentinelReset = rawTitle == SENTINEL_ALICEHUB_RESET
        val isQuitDialog = isSentinelQuit || (
            rawTitle.equals("xsystem4", ignoreCase = true) && (
                rawMessage.contains("结束游戏") ||
                    rawMessage.contains("終了しますか") ||
                    rawMessage.contains("Exit", ignoreCase = true) ||
                    rawMessage.contains("Quit", ignoreCase = true)
                )
            )
        val isErrorDialog = (flags and SDL_MESSAGEBOX_ERROR) != 0 ||
            rawTitle.contains("Error", ignoreCase = true)

        val displayTitle = when {
            isSentinelReset -> uiCtx.getString(R.string.game_reset_title)
            isQuitDialog -> uiCtx.getString(R.string.game_exit_title)
            isErrorDialog -> uiCtx.getString(R.string.error)
            rawTitle.isBlank() || rawTitle.equals("xsystem4", ignoreCase = true) ->
                uiCtx.getString(R.string.app_name)
            else -> rawTitle
        }

        val displayMessage = when {
            isSentinelReset -> uiCtx.getString(R.string.game_reset_message)
            isSentinelQuit -> uiCtx.getString(R.string.game_exit_message)
            else -> rawMessage
                .replace("\r\n", "\n")
                .replace(Regex("\n{2,}"), "\n")
                .trim()
        }

        data class MsgBtnSpec(
            val id: Int,
            val bFlags: Int,
            val label: String,
            val isPrimary: Boolean,
            val isEscape: Boolean
        )

        val rawSpecs = buttonTexts.indices.map { idx ->
            val rawLabel = buttonTexts[idx].orEmpty()
            val bFlag = buttonFlags.getOrElse(idx) { 0 }
            val bId = buttonIds.getOrElse(idx) { idx }
            val localized = when {
                rawLabel.equals("OK", ignoreCase = true) -> uiCtx.getString(R.string.ok)
                rawLabel.equals("Cancel", ignoreCase = true) -> uiCtx.getString(R.string.cancel)
                rawLabel.equals("Stop", ignoreCase = true) -> uiCtx.getString(R.string.dialog_btn_stop)
                rawLabel.equals("Continue", ignoreCase = true) -> uiCtx.getString(R.string.dialog_btn_continue)
                else -> rawLabel
            }
            val isEsc = (bFlag and SDL_BUTTON_ESCAPEKEY_DEFAULT) != 0 ||
                rawLabel.equals("Cancel", ignoreCase = true)
            val isPrim = !isEsc && (
                (bFlag and SDL_BUTTON_RETURNKEY_DEFAULT) != 0 ||
                    buttonTexts.size == 1 ||
                    rawLabel.equals("OK", ignoreCase = true)
                )
            MsgBtnSpec(bId, bFlag, localized, isPrim, isEsc)
        }

        val orderedSpecs = rawSpecs.sortedBy { spec ->
            when {
                spec.isEscape -> 0
                !spec.isPrimary -> 1
                else -> 2
            }
        }

        if (isErrorDialog) {
            val report = ErrorReportKit.buildFromGameMessageBox(
                context = this,
                rawTitle = rawTitle,
                rawMessage = rawMessage,
                gameRoot = currentGameRoot(),
                saveDir = currentSaveDir(),
                hasMultipleChoices = orderedSpecs.size > 1
            )
            val errorSpecs = orderedSpecs.map { spec ->
                ErrorDialogButtonSpec(
                    id = spec.id,
                    label = spec.label,
                    isPrimary = spec.isPrimary,
                    isEscape = spec.isEscape,
                    isReturnDefault = (spec.bFlags and SDL_BUTTON_RETURNKEY_DEFAULT) != 0
                )
            }
            val dlg = ErrorReportKit.showInGameErrorDialog(
                activity = this,
                report = report,
                decisionSpecs = errorSpecs,
                onSelected = { selectedId ->
                    messageboxSelection[0] = selectedId
                },
                onDismissed = {
                    activeMessageBoxDialog = null
                    finishMessageBoxWait()
                }
            )
            activeMessageBoxDialog = dlg
            if (dlg == null) {
                finishMessageBoxWait()
            }
            return
        }

        val dialog = Dialog(this)
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE)
        activeMessageBoxDialog = dialog

        val keyMapping = SparseArray<Button>()
        var escapeButtonId: Int? = null
        var selectionMade = false

        val dm = resources.displayMetrics
        val cardWidth = dp(332).coerceAtMost((dm.widthPixels - dp(48)).coerceAtLeast(dp(260)))
        val cardRadius = uiCtx.resources.getDimension(R.dimen.ui_radius_dialog)

        val card = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
            val padH = dp(24)
            setPadding(padH, dp(22), padH, dp(20))
            elevation = dp(20).toFloat()
            background = GradientDrawable().apply {
                cornerRadius = cardRadius
                setColor(UiKit.surfaceDialogColor(uiCtx))
                setStroke(dp(1), uiCtx.getColor(R.color.ui_outline))
            }
            clipToOutline = true
            isClickable = true
        }

        val titleView = TextView(uiCtx).apply {
            text = displayTitle
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 19f)
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(uiCtx.getColor(R.color.ui_text_primary))
        }
        card.addView(
            titleView,
            LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        )

        if (displayMessage.isNotEmpty()) {
            val messageView = TextView(uiCtx).apply {
                text = displayMessage
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
                setTextColor(uiCtx.getColor(R.color.ui_text_secondary))
                setLineSpacing(dp(3).toFloat(), 1.18f)
            }
            val msgScroll = ScrollView(uiCtx).apply {
                isVerticalScrollBarEnabled = true
                addView(
                    messageView,
                    FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    )
                )
            }
            card.addView(
                msgScroll,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = dp(12)
                }
            )
        }

        if (orderedSpecs.isNotEmpty()) {
            val btnRow = LinearLayout(uiCtx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.END or Gravity.CENTER_VERTICAL
            }
            val mediumFont = Typeface.create("sans-serif-medium", Typeface.NORMAL)

            orderedSpecs.forEachIndexed { index, spec ->
                val btn = Button(uiCtx).apply {
                    text = spec.label
                    isAllCaps = false
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
                    typeface = mediumFont
                    gravity = Gravity.CENTER
                    minHeight = dp(42)
                    minimumHeight = dp(42)
                    elevation = 0f
                    stateListAnimator = null
                    setPadding(dp(14), dp(8), dp(14), dp(8))
                    if (spec.isPrimary) {
                        if (isErrorDialog) {
                            background = uiCtx.getDrawable(R.drawable.bg_btn_danger)?.mutate()
                            setTextColor(uiCtx.getColor(R.color.tone_danger_fg))
                        } else {
                            background = uiCtx.getDrawable(R.drawable.bg_btn_filled)?.mutate()
                            setTextColor(UiKit.onPrimaryColor(uiCtx))
                        }
                    } else {
                        background = uiCtx.getDrawable(R.drawable.bg_btn_tonal)?.mutate()
                        setTextColor(uiCtx.getColor(R.color.ui_text_primary))
                    }
                    setOnClickListener {
                        selectionMade = true
                        messageboxSelection[0] = spec.id
                        dialog.dismiss()
                    }
                }
                if ((spec.bFlags and SDL_BUTTON_RETURNKEY_DEFAULT) != 0 || spec.isPrimary) {
                    keyMapping.put(KeyEvent.KEYCODE_ENTER, btn)
                    keyMapping.put(KeyEvent.KEYCODE_NUMPAD_ENTER, btn)
                }
                if (spec.isEscape) {
                    escapeButtonId = spec.id
                    keyMapping.put(KeyEvent.KEYCODE_ESCAPE, btn)
                    keyMapping.put(KeyEvent.KEYCODE_BACK, btn)
                }
                val lp = if (orderedSpecs.size == 1) {
                    LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    )
                } else {
                    LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                        if (index > 0) marginStart = dp(10)
                    }
                }
                btnRow.addView(btn, lp)
            }

            card.addView(
                btnRow,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = dp(22)
                }
            )
        }

        val backdrop = FrameLayout(this).apply {
            setOnClickListener {
                val escId = escapeButtonId
                if (escId != null) {
                    selectionMade = true
                    messageboxSelection[0] = escId
                    dialog.dismiss()
                }
            }
            addView(
                card,
                FrameLayout.LayoutParams(
                    cardWidth,
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                    Gravity.CENTER
                )
            )
        }

        dialog.setContentView(backdrop)
        dialog.setCancelable(escapeButtonId != null)
        dialog.setCanceledOnTouchOutside(escapeButtonId != null)
        dialog.setOnCancelListener {
            val escId = escapeButtonId
            if (!selectionMade && escId != null) {
                selectionMade = true
                messageboxSelection[0] = escId
            }
        }
        dialog.setOnDismissListener {
            if (activeMessageBoxDialog === dialog) {
                activeMessageBoxDialog = null
            }
            finishMessageBoxWait()
        }
        dialog.setOnKeyListener { _, keyCode, event ->
            val mapped = keyMapping.get(keyCode)
            if (mapped != null) {
                if (event.action == KeyEvent.ACTION_UP && !event.isCanceled) {
                    mapped.performClick()
                }
                true
            } else if (keyCode == KeyEvent.KEYCODE_BACK) {
                true
            } else {
                false
            }
        }

        dialog.window?.apply {
            setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
            setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
            setGravity(Gravity.CENTER)
            setDimAmount(0.55f)
            addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND)
            addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE)
        }

        if (isDestroying || isFinishing || isDestroyed) {
            if (activeMessageBoxDialog === dialog) {
                activeMessageBoxDialog = null
            }
            finishMessageBoxWait()
            return
        }
        try {
            dialog.show()
        } catch (e: WindowManager.BadTokenException) {
            Log.w("XSystem4Activity", "Cannot show messagebox dialog: invalid window token", e)
            if (activeMessageBoxDialog === dialog) {
                activeMessageBoxDialog = null
            }
            finishMessageBoxWait()
            return
        } catch (e: Exception) {
            Log.w("XSystem4Activity", "Failed to show messagebox dialog", e)
            if (activeMessageBoxDialog === dialog) {
                activeMessageBoxDialog = null
            }
            finishMessageBoxWait()
            return
        }

        dialog.window?.let { dlgWin ->
            @Suppress("DEPRECATION")
            dlgWin.decorView.systemUiVisibility = window.decorView.systemUiVisibility
            dlgWin.clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE)
        }
    }

    override fun getLibraries(): Array<String> {
        return arrayOf("SDL2", when {
            isLegacySystem3Game -> "system3"
            isSystem3xGame() -> "xsystem35"
            else -> "xsystem4"
        })
    }

    override fun getArguments(): Array<String> {
        val saveFolder = currentSaveDir()?.takeIf { it.isNotEmpty() } ?: run {
            runOnUiThread { finish() }
            return emptyArray()
        }
        val gameRoot = currentGameRoot()?.takeIf { it.isNotEmpty() } ?: run {
            runOnUiThread { finish() }
            return emptyArray()
        }
        GameCatalog.writeRunningGameRoot(this, gameRoot)
        val devCfg = launchConfig
        devCfg.applyRenderSettings(SDLActivity::nativeSetenv, DeveloperConfig.shaderCacheDir(this))
        applyUpscalingEnvInternal(launchedUpscaling, SDLActivity::nativeSetenv)
        val crashLogPath = java.io.File(getExternalFilesDir(null) ?: filesDir, "crash.log").absolutePath
        SDLActivity.nativeSetenv("XSYSTEM4_CRASH_LOG_PATH", crashLogPath)
        val aiLaunchCfg = AiTranslateConfig.load(this).effectiveForGame(this, currentAiTranslateGameKey())
        if (aiLaunchCfg.enabled && aiLaunchCfg.isInjectMode) {
            SDLActivity.nativeSetenv("XSYSTEM4_AI_INJECT_FONTS", "1")
        }
        if (devCfg.fullLogEnabled) {
            val fullLogPath = DeveloperLogger.fullLogFile(this).absolutePath
            SDLActivity.nativeSetenv("ALICEHUB_FULL_LOG_PATH", fullLogPath)
            SDLActivity.nativeSetenv("ALICEHUB_VERBOSE_LOG", "1")
        }
        if (devCfg.sdlVerboseLog) {
            SDLActivity.nativeSetenv("ALICEHUB_SDL_VERBOSE", "1")
        }
        if (devCfg.resumeTraceEnabled || devCfg.fullLogEnabled) {
            SDLActivity.nativeSetenv("ALICEHUB_RESUME_TRACE", "1")
        }
        val effectiveEngineLogLv = devCfg.effectiveEngineLogLevel()
        if (effectiveEngineLogLv > 0) {
            SDLActivity.nativeSetenv("ALICEHUB_ENGINE_LOG_LEVEL", effectiveEngineLogLv.toString())
        }
        if (devCfg.sys35RendererOverride != DeveloperConfig.RENDERER_AUTO) {
            SDLActivity.nativeSetenv("ALICEHUB_2D_RENDERER", devCfg.sys35RendererOverride)
        }
        if (devCfg.audioDriverOverride != DeveloperConfig.AUDIO_AUTO) {
            SDLActivity.nativeSetenv("SDL_AUDIODRIVER", devCfg.audioDriverOverride)
        } else if (Build.SUPPORTED_ABIS.any { it == "x86_64" || it == "x86" }) {
            // x86/x86_64 Android emulators can hang in AAudio STARTING on first write;
            // fall back to SDL's Java AudioTrack backend on x86 hosts.
            SDLActivity.nativeSetenv("SDL_AUDIODRIVER", "android")
        }
        if (isLegacySystem3Game) {
            GameModifierBridge.markAlreadyLoaded(isSystem35 = false, isSystem3 = true)
            val sys3ModId = currentLegacySystem3ModifierId()
            if (sys3ModId != null) {
                val mask = GameModifierBridge.getSavedGenericLockMask(this, sys3ModId)
                SDLActivity.nativeSetenv("ALICEHUB_SYS3_MODIFIER_LOCKS", mask.toString())
                try {
                    GameModifierBridge.nativeSetGameLiveLocks(sys3ModId, mask)
                } catch (_: Throwable) {
                }
            }
            lastSyncedConfigSeq = GameModifierBridge.getConfigSeq(this)
            val sys13Args = mutableListOf("-gamedir", gameRoot, "-savedir", saveFolder)
            sys13Args.addAll(DeveloperConfig.parseExtraArgs(devCfg.extraEngineArgs))
            if (devCfg.fullLogEnabled) {
                DeveloperLogger.appendLine(
                    this,
                    "XSystem4Activity",
                    "INFO",
                    "Launching System 1-3: root=$gameRoot save=$saveFolder args=$sys13Args overrides=${devCfg.activeOverrideTags()}"
                )
            }
            return sys13Args.toTypedArray()
        }
        val sys3x = isSystem3xGame()
        GameModifierBridge.markAlreadyLoaded(isSystem35 = sys3x)
        val resolvedFontId = launchedGameFontId ?: FontAdjustments.fontIdForPath(this, launchedGameFont).also {
            launchedGameFontId = it
        }
        try {
            GameModifierBridge.syncNativeConfigPath(this)
            val scaleKey = currentUiScaleGameKey()
            GameModifierBridge.syncUiScaleToNativeWithFontId(this, scaleKey, launchedGameFont, resolvedFontId)
            GameModifierBridge.syncGameSpeedToNative(this, scaleKey)
            GameModifierBridge.syncAudioMixerToNative(this, scaleKey)
            syncAllLocksToNative()
            lastSyncedConfigSeq = GameModifierBridge.getConfigSeq(this)
            activeGamepadProfile = GamepadBridge.loadAndSyncToNative(this, currentGamepadProfileKey())
        } catch (_: Throwable) {
        }
        if (sys3x) {
            val scaleKey = currentUiScaleGameKey()
            val fontId = resolvedFontId
            // xsystem35 resets its typography overrides at startup and reads them back from
            // these environment variables, so pass the active font's effective values directly.
            SDLActivity.nativeSetenv(
                "XSYS35_FONT_SCALE",
                FontAdjustments.effectiveFontSizePercentForFontId(this, scaleKey, fontId).toString()
            )
            SDLActivity.nativeSetenv(
                "XSYS35_LETTER_SPACING",
                FontAdjustments.effectiveLetterSpacingPercentForFontId(this, scaleKey, fontId).toString()
            )
            SDLActivity.nativeSetenv(
                "XSYS35_LINE_SPACING",
                FontAdjustments.effectiveLineSpacingPercentForFontId(this, scaleKey, fontId).toString()
            )
            SDLActivity.nativeSetenv(
                "XSYS35_OVERFLOW_GUARD",
                if (FontAdjustments.effectiveOverflowGuardForFontId(this, scaleKey, fontId)) "1" else "0"
            )
            val s35Gid = currentSystem35ModifierId()
            val s35ModGame = s35Gid ?: if (isEscalayerGame()) "escalayer" else ""
            SDLActivity.nativeSetenv("XSYSTEM35_MODIFIER_GAME", s35ModGame)
            val s35LocksMask = when {
                s35Gid != null -> GameModifierBridge.getSavedGenericLockMask(this, s35Gid)
                isEscalayerGame() -> GameModifierBridge.getSavedEscLockMask(this)
                else -> 0
            }
            SDLActivity.nativeSetenv("XSYSTEM35_MODIFIER_LOCKS", s35LocksMask.toString())
            val rootFile = java.io.File(gameRoot)
            val isSys39 = rootFile.listFiles()?.any { f ->
                f.isFile && (
                    f.name.equals("System39.ini", ignoreCase = true) ||
                        f.name.equals("System39.ain", ignoreCase = true)
                    )
            } == true
            GameCatalog.writeRunningTextEncoding(this, launchedTextEncoding)
            GameCatalog.writeRunningGameFont(this, launchedGameFont)
            val baseArgs = if (isSys39) {
                mutableListOf("-gamedir", gameRoot, "-savedir", saveFolder, "-saveformat", "system39")
            } else {
                mutableListOf("-gamedir", gameRoot, "-savedir", saveFolder)
            }
            appendGameFontArgs(baseArgs, launchedGameFont, system35 = true)
            appendDeveloperSystem35Args(baseArgs, devCfg)
            val finalArgs = GameTextEncoding.applySystem35Args(baseArgs, launchedTextEncoding)
            if (devCfg.fullLogEnabled) {
                DeveloperLogger.appendLine(
                    this,
                    "XSystem4Activity",
                    "INFO",
                    "Launching System 3.x: root=$gameRoot save=$saveFolder args=${finalArgs.toList()} overrides=${devCfg.activeOverrideTags()}"
                )
            }
            return finalArgs
        }
        val launchTarget = resolveSystem4LaunchArg(gameRoot, launchedBootEntry)
        GameCatalog.writeRunningLaunchTarget(this, launchTarget)
        GameCatalog.writeRunningTextEncoding(this, launchedTextEncoding)
        GameCatalog.writeRunningGameFont(this, launchedGameFont)
        val saveFmt = resolveSystem4SaveFormat(devCfg)
        val baseArgs = mutableListOf("--save-folder", saveFolder, "--save-format=$saveFmt")
        appendGameFontArgs(baseArgs, launchedGameFont, system35 = false)
        appendDeveloperSystem4Args(baseArgs, devCfg)
        baseArgs.add(launchTarget)
        val finalArgs = GameTextEncoding.applySystem4Args(baseArgs, launchedTextEncoding)
        if (devCfg.fullLogEnabled) {
            DeveloperLogger.appendLine(
                this,
                "XSystem4Activity",
                "INFO",
                "Launching System 4.x: root=$gameRoot save=$saveFolder target=$launchTarget args=${finalArgs.toList()} overrides=${devCfg.activeOverrideTags()}"
            )
        }
        return finalArgs
    }

    internal fun syncLockMasksFromNativeForExit() {
        if (launchedGameRoot == null) return
        try {
            val localSeq = maxOf(lastSyncedConfigSeq, GameModifierBridge.getLastWrittenConfigSeq())
            when {
                isLegacySystem3Game -> Unit
                isSystem3xGame() -> {
                    val s35Gid = currentSystem35ModifierId()
                    when {
                        s35Gid != null -> GameModifierBridge.syncGenericS35LockMaskFromNative(this, s35Gid, localSeq)
                        isEscalayerGame() -> GameModifierBridge.syncEscLockMaskFromNative(this, localSeq)
                        else -> Unit
                    }
                }
                else -> GameModifierBridge.syncLockMaskFromNative(this, localSeq)
            }
        } catch (_: Throwable) {
        }
    }

    internal fun resumeNativeForCleanQuit() {
        try {
            resumeNativeThread()
        } catch (_: Throwable) {
        }
        try {
            SDLActivity.nativeResume()
        } catch (_: Throwable) {
        }
    }

    internal fun flushStateBeforeForceExit() {
        isDestroying = true
        aiTranslatorOverlay?.destroy()
        aiTranslatorOverlay = null
        if (launchedGameRoot != null) {
            GameModifierBridge.clearActiveUiScaleGameKey()
            syncLockMasksFromNativeForExit()
        }
        try {
            if (!isLegacySystem3Game && isSystem3xGame()) {
                xsystem35Midi.release()
            }
        } catch (_: Throwable) {
        }
    }

    override fun finish() {
        if (launchedGameRoot != null && isLegacySystem3Game) {
            GameCatalog.clearRunningGameRoot(this)
        }
        super.finish()
    }

    override fun onDestroy() {
        isDestroying = true
        modifierOverlay?.cancelPendingForceExit()
        aiTranslatorOverlay?.destroy()
        aiTranslatorOverlay = null
        developerDebugHud?.detach()
        developerDebugHud = null
        SDLActivity.setResumeTraceOverride(false, null)
        unregisterModernBackCallback()
        unregisterControllerListener()
        virtualGamepadView?.releaseAllInputs()
        try {
            GamepadBridge.nativeClearVirtualInputs()
        } catch (_: Throwable) {
        }
        activeMessageBoxDialog?.let { dlg ->
            if (!isDestroyed && dlg.isShowing) {
                try {
                    dlg.dismiss()
                } catch (_: Throwable) {
                }
            }
        }
        activeMessageBoxDialog = null
        finishMessageBoxWait()
        activeInputDialog?.let { dlg ->
            if (!isDestroyed && dlg.isShowing) {
                try {
                    dlg.dismiss()
                } catch (_: Throwable) {
                }
            }
        }
        activeInputDialog = null
        activeInputWaitCanceller?.invoke()
        activeInputWaitCanceller = null
        setCtrlSkipLatched(false)
        resetMovieSkipOverlay()
        dismissScreenshotBanner()
        if (launchedGameRoot != null) {
            GameCatalog.clearRunningGameRoot(this)
            GameModifierBridge.clearActiveUiScaleGameKey()
            syncLockMasksFromNativeForExit()
            // Wake the per-game hub (main process) so its play button can switch to
            // "Start Game" without polling; the :game process may finish tearing down
            // after the hub Activity has already resumed.
            try {
                sendBroadcast(Intent(GameCatalog.ACTION_GAME_PROCESS_EXITED).setPackage(packageName))
            } catch (_: Throwable) {
            }
        }
        virtualGamepadView = null
        virtualCursorView = null
        ctrlPill = null
        ctrlOverlayContainer = null
        screenshotOverlayBtn = null
        screenshotOverlayContainer = null
        modifierOverlay?.detach()
        val sdlThread = mSDLThread
        if (sdlThread != null && sdlThread.isAlive) {
            // Dismissing the dedicated game task from Recents destroys an already-paused
            // Activity. Request a direct native quit first so games with close hooks or
            // quit confirmation dialogs exit cleanly without waiting for the watchdog,
            // then wake SDL before SDLActivity joins the native thread.
            GameModifierBridge.quitGame()
            resumeNativeForCleanQuit()
            armSdlDestroyWatchdog(sdlThread)
        }
        try {
            // Let SDL stop and join its native thread before terminating the game process.
            super.onDestroy()
        } finally {
            try {
                if (!isLegacySystem3Game && isSystem3xGame()) {
                    xsystem35Midi.release()
                }
            } finally {
                Process.killProcess(Process.myPid())
            }
        }
    }

    override fun onUnhandledMessage(command: Int, param: Any?): Boolean {
        when (command) {
            COMMAND_SHOW_WAIT_MESSAGE -> {
                val show = ((param as? Number)?.toInt() ?: 0) != 0
                loadingLabel?.visibility = if (show) View.VISIBLE else View.GONE
                if (!show) {
                    ensureOverlaysAttached()
                }
                return true
            }
            COMMAND_TOGGLE_CTRL_OVERLAY -> {
                val lastCancel = lastTouchCancelledUptimeMs
                val recentlyCancelled =
                    lastCancel > 0L && (SystemClock.uptimeMillis() - lastCancel) in 0L until 250L
                if (!recentlyCancelled &&
                    GameModifierBridge.isCtrlOverlayEnabled(this) &&
                    GameModifierBridge.isCtrlEdgeToggleEnabled(this)
                ) {
                    toggleCtrlOverlay()
                }
                return true
            }
            COMMAND_MOVIE_SKIP_STATE -> {
                updateMovieSkipOverlay((param as? Number)?.toInt() ?: MOVIE_SKIP_UI_HIDDEN)
                return true
            }
            COMMAND_CURSOR_STATE -> {
                virtualCursorView?.updateFromPackedParam((param as? Number)?.toInt() ?: 0)
                return true
            }
            COMMAND_GAMEPAD_UI_EVENT -> {
                val p = (param as? Number)?.toInt() ?: 0
                val evType = p and 0xFF
                val arg = (p ushr 8) and 0xFF
                when (evType) {
                    GAMEPAD_UI_EMU_CMD -> when (arg) {
                        GamepadBridge.EMU_TOGGLE_VPAD -> {
                            val shown = toggleVirtualGamepadEnabled()
                            Toast.makeText(
                                this,
                                GamepadBridge.tr(
                                    this,
                                    if (shown) "已显示屏幕虚拟手柄" else "已隐藏屏幕虚拟手柄",
                                    if (shown) "仮想ゲームパッドを表示" else "仮想ゲームパッドを非表示",
                                    if (shown) "Virtual Gamepad shown" else "Virtual Gamepad hidden"
                                ),
                                Toast.LENGTH_SHORT
                            ).show()
                        }
                        GamepadBridge.EMU_OPEN_MENU -> {
                            ensureOverlaysAttached()
                            modifierOverlay?.openMainMenu()
                        }
                        GamepadBridge.EMU_SCREENSHOT -> captureCleanScreenshot()
                        GamepadBridge.EMU_OPEN_EDITOR -> enterLayoutEditorMode()
                        GamepadBridge.EMU_QUICKSAVE -> triggerQuickSaveShortcut(isLoad = false)
                        GamepadBridge.EMU_QUICKLOAD -> triggerQuickSaveShortcut(isLoad = true)
                        GamepadBridge.EMU_TOGGLE_ABXY_SWAP -> virtualGamepadView?.toggleAbxySwap()
                    }
                    GAMEPAD_UI_CONTROLLER_COUNT -> {
                        nativePadCount = arg
                        updatePhysicalPadPresence(showToast = false)
                    }
                }
                return true
            }
            COMMAND_OPEN_PLAYING_MANUAL -> {
                val gameRoot = launchedGameRoot?.takeIf { it.isNotEmpty() } ?: return true
                val manualDir = java.io.File(gameRoot, "Manual")
                if (manualDir.isDirectory) {
                    val manualIntent = android.content.Intent(this, ManualActivity::class.java).apply {
                        val url = android.net.Uri.fromFile(java.io.File(manualDir, "index.html")).toString()
                        putExtra(ManualActivity.EXTRA_URL, url)
                    }
                    startActivity(manualIntent)
                }
                return true
            }
        }
        return super.onUnhandledMessage(command, param)
    }

    @Suppress("unused")
    fun inputString(oldVal: String, maxLen: Int): String? = inputString("", oldVal, maxLen)

    // Native JNI helpers invoked by the SDL engines.
    @Suppress("unused")
    fun inputString(msg: String, oldVal: String, maxLen: Int): String? {
        if (isDestroying || isFinishing || isDestroyed) return null
        val lock = Object()
        var done = false
        var value: String? = null
        fun finish(out: String? = value) {
            synchronized(lock) {
                if (!done) {
                    value = out
                    done = true
                    lock.notifyAll()
                }
            }
        }
        val cancelWait: () -> Unit = { finish(null) }
        activeInputWaitCanceller = cancelWait
        if (isDestroying || isFinishing || isDestroyed) {
            finish(null)
        }
        runOnUiThread {
            if (isDestroying || isFinishing || isDestroyed) {
                finish(null)
                return@runOnUiThread
            }
            var dlg: AlertDialog? = null
            try {
                val uiCtx = AppSettings.wrapDialogContext(this)
                val input = EditText(uiCtx).apply {
                    inputType = InputType.TYPE_CLASS_TEXT
                    textSize = 15f
                    setTextColor(uiCtx.getColor(R.color.ui_text_primary))
                    setHintTextColor(uiCtx.getColor(R.color.ui_text_tertiary))
                    setText(oldVal)
                    setSelection(text.length)
                }
                val dialog = AlertDialog.Builder(uiCtx)
                    .setMessage(msg)
                    .setView(UiKit.dialogContent(uiCtx, input))
                    .setPositiveButton(R.string.ok) { _, _ ->
                        val s = input.text.toString()
                        val bounded = if (maxLen <= 0) "" else if (s.length <= maxLen) s else s.substring(0, maxLen)
                        finish(bounded)
                    }
                    .setNegativeButton(R.string.cancel) { _, _ ->
                        finish(null)
                    }
                    .setOnCancelListener {
                        finish(null)
                    }
                    .setOnDismissListener { d ->
                        if (activeInputDialog === d) {
                            activeInputDialog = null
                        }
                        finish()
                    }
                    .create()
                dlg = dialog
                activeInputDialog = dialog
                dialog.show()
                UiKit.tintAlertDialog(dialog, currentGameAccentColor())
            } catch (e: WindowManager.BadTokenException) {
                Log.w("XSystem4Activity", "Cannot show inputString dialog: invalid window token", e)
                if (activeInputDialog === dlg) {
                    activeInputDialog = null
                }
                finish(null)
            } catch (e: Exception) {
                Log.w("XSystem4Activity", "Failed to show inputString dialog", e)
                if (activeInputDialog === dlg) {
                    activeInputDialog = null
                }
                finish(null)
            }
        }
        try {
            synchronized(lock) {
                while (!done) {
                    try {
                        lock.wait()
                    } catch (_: InterruptedException) {
                        Thread.currentThread().interrupt()
                        break
                    }
                }
                return value
            }
        } finally {
            if (activeInputWaitCanceller === cancelWait) {
                activeInputWaitCanceller = null
            }
        }
    }

    @Suppress("unused")
    fun inputNumber(msg: String, min: Int, max: Int, initial: Int): Int {
        if (isDestroying || isFinishing || isDestroyed) return -1
        val (low, high, clampedInit) = normalizeInputNumberBounds(min, max, initial)
        val lock = Object()
        var done = false
        var value = -1
        fun finish(out: Int = value) {
            synchronized(lock) {
                if (!done) {
                    value = out
                    done = true
                    lock.notifyAll()
                }
            }
        }
        val cancelWait: () -> Unit = { finish(-1) }
        activeInputWaitCanceller = cancelWait
        if (isDestroying || isFinishing || isDestroyed) {
            finish(-1)
        }
        runOnUiThread {
            if (isDestroying || isFinishing || isDestroyed) {
                finish(-1)
                return@runOnUiThread
            }
            var dlg: AlertDialog? = null
            try {
                val uiCtx = AppSettings.wrapDialogContext(this)
                val inputView: View
                val readValue: () -> Int
                if (low < 0) {
                    val edit = EditText(uiCtx).apply {
                        inputType = InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_SIGNED
                        textSize = 15f
                        setTextColor(uiCtx.getColor(R.color.ui_text_primary))
                        setHintTextColor(uiCtx.getColor(R.color.ui_text_tertiary))
                        setText(clampedInit.toString())
                        setSelection(text.length)
                        hint = "$low .. $high"
                    }
                    inputView = UiKit.dialogContent(uiCtx, edit)
                    readValue = { parseClampedInputNumber(edit.text?.toString(), low, high, clampedInit) }
                } else {
                    val picker = NumberPicker(uiCtx).apply {
                        minValue = low
                        maxValue = high
                        this.value = clampedInit
                    }
                    inputView = picker
                    readValue = {
                        picker.clearFocus()
                        picker.value.coerceIn(low, high)
                    }
                }
                val dialog = AlertDialog.Builder(uiCtx)
                    .setMessage(msg)
                    .setView(inputView)
                    .setPositiveButton(R.string.ok) { _, _ ->
                        finish(readValue())
                    }
                    .setNegativeButton(R.string.cancel) { _, _ ->
                        finish(-1)
                    }
                    .setOnCancelListener {
                        finish(-1)
                    }
                    .setOnDismissListener { d ->
                        if (activeInputDialog === d) {
                            activeInputDialog = null
                        }
                        finish()
                    }
                    .create()
                dlg = dialog
                activeInputDialog = dialog
                dialog.show()
                UiKit.tintAlertDialog(dialog, currentGameAccentColor())
            } catch (e: WindowManager.BadTokenException) {
                Log.w("XSystem4Activity", "Cannot show inputNumber dialog: invalid window token", e)
                if (activeInputDialog === dlg) {
                    activeInputDialog = null
                }
                finish(-1)
            } catch (e: Exception) {
                Log.w("XSystem4Activity", "Failed to show inputNumber dialog", e)
                if (activeInputDialog === dlg) {
                    activeInputDialog = null
                }
                finish(-1)
            }
        }
        try {
            synchronized(lock) {
                while (!done) {
                    try {
                        lock.wait()
                    } catch (_: InterruptedException) {
                        Thread.currentThread().interrupt()
                        break
                    }
                }
                return value
            }
        } finally {
            if (activeInputWaitCanceller === cancelWait) {
                activeInputWaitCanceller = null
            }
        }
    }

    @Suppress("unused")
    fun midiStart(path: String, loop: Int) = xsystem35Midi.start(path, loop)

    @Suppress("unused")
    fun midiStop() = xsystem35Midi.stop()

    @Suppress("unused")
    fun midiPause() = xsystem35Midi.pause()

    @Suppress("unused")
    fun midiUnpause() = xsystem35Midi.unpause()

    @Suppress("unused")
    fun midiSetVolume(gain: Float) = xsystem35Midi.setVolume(gain)

    @Suppress("unused")
    fun midiFadeStart(durationMs: Int, targetGain: Float, stopAfter: Boolean) =
        xsystem35Midi.fadeStart(durationMs, targetGain, stopAfter)

    @Suppress("unused")
    fun midiIsFading(): Boolean = xsystem35Midi.isFading()

    @Suppress("unused")
    fun midiCurrentPosition(): Int = xsystem35Midi.currentPosition()

    private class XSystem35MidiPlayer(context: Context) {
        private val lock = Any()
        private val appContext = context.applicationContext
        private val audioManager = appContext.getSystemService(Context.AUDIO_SERVICE) as? AudioManager
        private val mainHandler = Handler(Looper.getMainLooper())
        private var player: MediaPlayer? = MediaPlayer().apply {
            setAudioAttributes(
                AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_GAME)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                    .build()
            )
        }
        private var focusRequest: AudioFocusRequest? = null
        private var hasAudioFocus = false
        private var active = false
        private var pausedByGame = false
        private var pausedByActivity = false
        private var pausedByFocus = false
        private var currentGain = 1.0f
        private var duckGain = 1.0f
        private var fadeGen = 0
        private var startGen = 0
        private var remainingRepeats = 0
        @Volatile
        private var fadingFlag = false

        private val focusListener = AudioManager.OnAudioFocusChangeListener { focusChange ->
            synchronized(lock) {
                when (focusChange) {
                    AudioManager.AUDIOFOCUS_GAIN -> {
                        hasAudioFocus = true
                        pausedByFocus = false
                        duckGain = 1.0f
                        applyVolumeLocked()
                        syncPlaybackStateLocked()
                    }
                    AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK -> {
                        duckGain = 0.25f
                        applyVolumeLocked()
                    }
                    AudioManager.AUDIOFOCUS_LOSS_TRANSIENT -> {
                        pausedByFocus = true
                        syncPlaybackStateLocked()
                    }
                    AudioManager.AUDIOFOCUS_LOSS -> {
                        hasAudioFocus = false
                        pausedByFocus = true
                        syncPlaybackStateLocked()
                    }
                }
            }
        }

        private fun requestFocusLocked(): Boolean {
            val am = audioManager ?: return true
            if (hasAudioFocus) return true
            val res = if (Build.VERSION.SDK_INT >= 26) {
                val req = focusRequest ?: AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                    .setAudioAttributes(
                        AudioAttributes.Builder()
                            .setUsage(AudioAttributes.USAGE_GAME)
                            .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                            .build()
                    )
                    .setOnAudioFocusChangeListener(focusListener, mainHandler)
                    .build().also { focusRequest = it }
                am.requestAudioFocus(req)
            } else {
                @Suppress("DEPRECATION")
                am.requestAudioFocus(
                    focusListener,
                    AudioManager.STREAM_MUSIC,
                    AudioManager.AUDIOFOCUS_GAIN
                )
            }
            hasAudioFocus = (res == AudioManager.AUDIOFOCUS_REQUEST_GRANTED)
            return hasAudioFocus
        }

        private fun abandonFocusLocked() {
            val am = audioManager ?: return
            if (!hasAudioFocus) return
            try {
                if (Build.VERSION.SDK_INT >= 26) {
                    focusRequest?.let { am.abandonAudioFocusRequest(it) }
                } else {
                    @Suppress("DEPRECATION")
                    am.abandonAudioFocus(focusListener)
                }
            } catch (_: Exception) {
            }
            hasAudioFocus = false
        }

        private fun applyVolumeLocked() {
            val mp = player ?: return
            val g = (currentGain * duckGain).coerceIn(0.0f, 1.0f)
            try {
                mp.setVolume(g, g)
            } catch (_: Exception) {
            }
        }

        private fun syncPlaybackStateLocked() {
            val mp = player ?: return
            if (!active) return
            val shouldPlay = !pausedByGame && !pausedByActivity && !pausedByFocus
            try {
                if (shouldPlay && !mp.isPlaying) {
                    mp.start()
                } else if (!shouldPlay && mp.isPlaying) {
                    mp.pause()
                }
            } catch (_: Exception) {
            }
        }

        fun start(path: String, loopCount: Int) {
            synchronized(lock) {
                val mp = player ?: return
                fadeGen++
                startGen++
                val myStartGen = startGen
                fadingFlag = false
                active = false
                pausedByGame = false
                pausedByFocus = false
                val infinite = loopCount <= 0
                remainingRepeats = if (infinite) 0 else (loopCount - 1).coerceAtLeast(0)
                try {
                    mp.reset()
                    mp.setAudioAttributes(
                        AudioAttributes.Builder()
                            .setUsage(AudioAttributes.USAGE_GAME)
                            .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                            .build()
                    )
                    mp.setDataSource(path)
                    mp.isLooping = infinite
                    mp.prepare()
                    mp.setOnCompletionListener {
                        synchronized(lock) {
                            if (myStartGen != startGen || !active || infinite) {
                                return@setOnCompletionListener
                            }
                            if (remainingRepeats > 0) {
                                remainingRepeats--
                                try {
                                    mp.seekTo(0)
                                    syncPlaybackStateLocked()
                                } catch (e: Exception) {
                                    Log.w("XSystem35Midi", "Cannot repeat midi: $path", e)
                                    active = false
                                    fadingFlag = false
                                    remainingRepeats = 0
                                }
                            } else {
                                active = false
                                fadingFlag = false
                            }
                        }
                    }
                    duckGain = 1.0f
                    applyVolumeLocked()
                    requestFocusLocked()
                    active = true
                    syncPlaybackStateLocked()
                } catch (e: Exception) {
                    Log.w("XSystem35Midi", "Cannot play midi: $path", e)
                    active = false
                    remainingRepeats = 0
                    mp.reset()
                }
            }
        }

        fun stop() {
            synchronized(lock) {
                fadeGen++
                startGen++
                fadingFlag = false
                remainingRepeats = 0
                val mp = player ?: return
                if (active) {
                    try {
                        mp.stop()
                    } catch (_: Exception) {
                    }
                    active = false
                }
                pausedByGame = false
                pausedByFocus = false
                abandonFocusLocked()
            }
        }

        fun pause() {
            synchronized(lock) {
                pausedByGame = true
                syncPlaybackStateLocked()
            }
        }

        fun unpause() {
            synchronized(lock) {
                pausedByGame = false
                if (active && !pausedByActivity) {
                    requestFocusLocked()
                    pausedByFocus = false
                }
                syncPlaybackStateLocked()
            }
        }

        fun setVolume(gain: Float) {
            synchronized(lock) {
                fadeGen++
                fadingFlag = false
                currentGain = gain.coerceIn(0.0f, 1.0f)
                applyVolumeLocked()
            }
        }

        fun fadeStart(durationMs: Int, targetGain: Float, stopAfter: Boolean) {
            val clampedTarget = targetGain.coerceIn(0.0f, 1.0f)
            synchronized(lock) {
                fadeGen++
                val myGen = fadeGen
                if (durationMs <= 0 || !active) {
                    fadingFlag = false
                    currentGain = clampedTarget
                    applyVolumeLocked()
                    if (stopAfter) stop()
                    return
                }
                val startGain = currentGain
                val startMs = SystemClock.uptimeMillis()
                val dur = durationMs.toLong().coerceAtLeast(1L)
                fadingFlag = true
                val step = object : Runnable {
                    override fun run() {
                        synchronized(lock) {
                            if (myGen != fadeGen || !active) {
                                if (myGen == fadeGen) fadingFlag = false
                                return
                            }
                            val elapsed = SystemClock.uptimeMillis() - startMs
                            val frac = (elapsed.toFloat() / dur.toFloat()).coerceIn(0.0f, 1.0f)
                            currentGain = startGain + (clampedTarget - startGain) * frac
                            applyVolumeLocked()
                            if (frac >= 1.0f) {
                                fadingFlag = false
                                if (stopAfter) {
                                    stop()
                                }
                            } else {
                                mainHandler.postDelayed(this, 20L)
                            }
                            Unit
                        }
                    }
                }
                mainHandler.post(step)
            }
        }

        fun isFading(): Boolean = fadingFlag

        fun currentPosition(): Int {
            synchronized(lock) {
                val mp = player ?: return -1
                return if (active) {
                    try {
                        mp.currentPosition
                    } catch (_: Exception) {
                        -1
                    }
                } else {
                    -1
                }
            }
        }

        fun onActivityPause() {
            synchronized(lock) {
                pausedByActivity = true
                syncPlaybackStateLocked()
            }
        }

        fun onActivityResume() {
            synchronized(lock) {
                pausedByActivity = false
                if (active && !pausedByGame) {
                    requestFocusLocked()
                    pausedByFocus = false
                }
                syncPlaybackStateLocked()
            }
        }

        fun release() {
            synchronized(lock) {
                fadeGen++
                startGen++
                fadingFlag = false
                remainingRepeats = 0
                active = false
                abandonFocusLocked()
                player?.let { mp ->
                    try {
                        mp.release()
                    } catch (_: Exception) {
                    }
                }
                player = null
                pausedByGame = false
                pausedByActivity = false
                pausedByFocus = false
            }
        }
    }
}
