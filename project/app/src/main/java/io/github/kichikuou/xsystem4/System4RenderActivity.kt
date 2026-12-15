package io.github.kichikuou.xsystem4

import android.content.Context
import android.content.pm.ActivityInfo
import android.os.Bundle
import android.os.Debug
import android.os.Process
import android.os.SystemClock
import android.util.Size
import android.view.Gravity
import android.view.WindowManager
import android.widget.FrameLayout
import org.libsdl.app.SDLActivity
import org.libsdl.app.SDLSurface

/** A single SDL session in :render_test. It never marks a game as running or opens a save. */
class System4RenderActivity : SDLActivity() {
    companion object {
        const val EXTRA_HEIGHT = "height"
        const val EXTRA_SPRITES = "sprites"
        private const val MB = 1024L * 1024L
    }

    private lateinit var config: DeveloperConfig.Config
    private var height = 720
    private var sprites = 96
    private var hud: DeveloperDebugHud? = null
    private var progress: RenderTestProgressView? = null
    private var firstFrameMs = -1L
    @Volatile private var nativeMb = 0L
    @Volatile private var javaMb = 0L
    @Volatile private var refreshHz = 0f

    override fun attachBaseContext(newBase: Context) {
        super.attachBaseContext(AppSettings.wrapThemeContext(newBase))
    }

    override fun getLibraries() = arrayOf("SDL2", "xsystem4")

    override fun getArguments(): Array<String> {
        config.applyRenderSettings(SDLActivity::nativeSetenv, DeveloperConfig.shaderCacheDir(this))
        return arrayOf("--render-test", height.toString(), sprites.toString())
    }

    override fun createSDLSurface(context: Context) = SDLSurface(context, config.targetFps)

    override fun setOrientationBis(w: Int, h: Int, resizable: Boolean, hint: String?) {
        requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        // SDL builds the surface during super.onCreate().
        config = DeveloperConfig.load(this)
        height = intent.getIntExtra(EXTRA_HEIGHT, height)
        sprites = intent.getIntExtra(EXTRA_SPRITES, sprites)
        super.onCreate(savedInstanceState)
        if (mBrokenLibraries) return
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        SDLActivity.setWindowStyle(true)
        val hudConfig = config.copy(
            showPerfHud = true, showTouchDebug = false, fullLogEnabled = false,
            audioDriverOverride = DeveloperConfig.AUDIO_AUTO
        )
        hud = DeveloperDebugHud(this, "Sys4", hudConfig, Size(height * 16 / 9, height))
            .also { it.attach() }
        val panel = RenderTestProgressView(this)
        progress = panel
        val inset = UiKit.dpInt(this, 20)
        addContentView(panel, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT,
            Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL
        ).apply { setMargins(inset, 0, inset, inset) })
        panel.post(updateProgress)
    }

    private val updateProgress = object : Runnable {
        override fun run() {
            val bar = progress ?: return
            if (isFinishing || isDestroyed) return
            if (DeveloperDebugHud.readNativeRenderedFrameCount() > 0L) {
                val now = SystemClock.elapsedRealtime()
                if (firstFrameMs < 0L) firstFrameMs = now
                // Only the overlay uses this clock. Native swap timestamps drive the result.
                bar.setElapsedMs(now - firstFrameMs)
                refreshHz = bar.display?.refreshRate ?: 0f
                nativeMb = Debug.getNativeHeapAllocatedSize() / MB
                val runtime = Runtime.getRuntime()
                javaMb = (runtime.totalMemory() - runtime.freeMemory()) / MB
            }
            bar.postDelayed(this, 250)
        }
    }

    // Called synchronously from SDL_main. SDLMain calls finish() as soon as nativeRunMain
    // returns, so setResult must not be posted to the UI queue.
    @Suppress("unused")
    fun onRenderTestComplete(intervalsUs: IntArray) {
        if (isFinishing || isDestroyed) return
        val result = RenderTestResult.fromSamples(
            height, sprites, config.targetFps, nativeMb, javaMb, refreshHz, intervalsUs
        ) ?: return
        setResult(RESULT_OK, result.toIntent())
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus && !mBrokenLibraries && !isFinishing && !isDestroyed) {
            SDLActivity.setWindowStyle(true)
            mSurface?.reapplyPreferredFrameRate()
        }
    }

    override fun onPause() {
        progress?.removeCallbacks(updateProgress)
        hud?.onPause()
        // A suspended EGL surface or time spent in the background invalidates this run.
        if (!isFinishing) finish()
        super.onPause()
    }

    override fun onDestroy() {
        progress?.removeCallbacks(updateProgress)
        progress = null
        hud?.detach()
        try {
            super.onDestroy() // SDL sends QUIT and joins its native thread.
        } finally {
            Process.killProcess(Process.myPid())
        }
    }
}
