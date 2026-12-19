package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.ActivityManager
import android.app.Dialog
import android.content.ClipData
import android.content.Context
import android.content.Intent
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.LayerDrawable
import android.graphics.drawable.RippleDrawable
import android.net.Uri
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.text.TextUtils
import android.util.Log
import android.util.SparseArray
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.view.Window
import android.view.WindowManager
import android.view.animation.DecelerateInterpolator
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Space
import android.widget.TextView
import android.widget.Toast
import java.io.File
import java.io.PrintWriter
import java.io.RandomAccessFile
import java.io.StringWriter
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.abs

internal data class ErrorDialogButtonSpec(
    val id: Int,
    val label: String,
    val isPrimary: Boolean,
    val isEscape: Boolean,
    val isReturnDefault: Boolean
)

internal object ErrorReportKit {
    const val REQ_EXPORT_ERROR_REPORT = 9208

    private const val TAG = "ErrorReportKit"
    private const val SEEN_MTIME_FILE = ".crash_seen_mtime"
    private const val LAST_ERROR_LOG_FILE = "last_error.log"
    private const val MAX_EXPORT_BYTES = 512 * 1024
    private const val MAX_DISPLAY_CHARS = 64 * 1024
    private const val STALE_SHARE_MS = 24L * 60L * 60L * 1000L

    enum class ErrorKind(val labelRes: Int) {
        FATAL(R.string.error_report_kind_fatal),
        SIGNAL(R.string.error_report_kind_signal),
        SCRIPT(R.string.error_report_kind_script),
        RUNTIME(R.string.error_report_kind_runtime)
    }

    data class ReportData(
        val kind: ErrorKind,
        val subtitle: String,
        val summary: String,
        val displayLogText: String,
        val exportText: String,
        val totalLines: Int,
        val totalBytes: Long,
        val suggestedFileName: String
    )

    @Volatile
    private var uncaughtHandlerInstalled: Boolean = false

    @Volatile
    private var pendingExportPayload: String? = null

    private var activeStandaloneDialog: Dialog? = null
    private var activeStandaloneDialogHostRef: java.lang.ref.WeakReference<Activity>? = null
    private val pendingCrashCheckInFlight = AtomicBoolean(false)
    @Volatile
    private var latestCrashCheckHostRef: java.lang.ref.WeakReference<Activity>? = null
    private val crashScanExecutor by lazy {
        Executors.newSingleThreadExecutor { runnable ->
            Thread(runnable, "AliceHub crash scan").apply { isDaemon = true }
        }
    }

    private val epochLineRegex = Regex("""^(Timestamp\s*:\s*)epoch:(\d+)\s*$""", RegexOption.MULTILINE)
    private val whitespaceRegex = Regex("""\s+""")

    fun installUncaughtExceptionHandler(context: Context) {
        if (uncaughtHandlerInstalled) return
        synchronized(this) {
            if (uncaughtHandlerInstalled) return
            val appCtx = context.applicationContext
            val previous = Thread.getDefaultUncaughtExceptionHandler()
            Thread.setDefaultUncaughtExceptionHandler { thread, throwable ->
                try {
                    writeJvmCrashLog(appCtx, thread, throwable)
                } catch (_: Throwable) {
                } finally {
                    if (previous != null) {
                        previous.uncaughtException(thread, throwable)
                    } else {
                        Process.killProcess(Process.myPid())
                    }
                }
            }
            uncaughtHandlerInstalled = true
        }
    }

    fun ensureSeenBaselineInitialized(context: Context, offsetMs: Long = 0L) {
        val marker = File(context.filesDir, SEEN_MTIME_FILE)
        if (!marker.exists()) {
            writeSeenCrashMtime(context, System.currentTimeMillis() + offsetMs)
        }
    }

    /**
     * Advances the seen-crash watermark to cover any existing crash logs after a storage root
     * switch or migration (where FUSE copy may reset file mtime to "now"). Never runs while a
     * game process is active so genuine live crashes are not masked.
     */
    fun markExistingCrashesSeen(context: Context) {
        if (isGameProcessRunning(context)) return
        val now = System.currentTimeMillis()
        val seen = readSeenCrashMtime(context)
        var maxObserved = 0L
        for (f in collectCrashLogCandidates(context)) {
            if (f.isFile && f.length() > 0L) {
                val m = minOf(f.lastModified(), now + 60_000L)
                if (m > maxObserved) maxObserved = m
            }
        }
        writeSeenCrashMtime(context, maxOf(seen, now, maxObserved))
    }

    fun parseEmbeddedTimestampUpperBoundMs(file: File): Long? {
        val header = readFileHeadUtf8(file, 2048)
        if (header.isEmpty()) return null
        val rawTs = extractHeaderField(header, "Timestamp")?.takeIf { it.isNotBlank() } ?: return null
        if (rawTs.startsWith("epoch:", ignoreCase = true)) {
            val sec = rawTs.substring(6).trim().toLongOrNull() ?: return null
            return if (sec > 0L) sec * 1000L + 999L else null
        }
        if (rawTs.equals("unknown", ignoreCase = true)) return null
        return try {
            val sdf = SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).apply {
                isLenient = false
            }
            val parsed = sdf.parse(rawTs) ?: return null
            if (parsed.time > 0L) parsed.time + 999L else null
        } catch (_: Throwable) {
            null
        }
    }

    fun effectiveCrashTimeMs(file: File): Long {
        val fileMtime = file.lastModified()
        if (fileMtime <= 0L) return 0L
        val embeddedUpper = parseEmbeddedTimestampUpperBoundMs(file)
        return if (embeddedUpper != null) minOf(fileMtime, embeddedUpper) else fileMtime
    }

    fun selectPendingCrashFile(candidates: Collection<File>, seenMtime: Long): Pair<File, Long>? {
        var newestFile: File? = null
        var newestEffectiveTime = 0L
        for (f in candidates) {
            if (f.isFile && f.length() > 0L) {
                val effective = effectiveCrashTimeMs(f)
                if (effective > seenMtime && effective > newestEffectiveTime) {
                    newestEffectiveTime = effective
                    newestFile = f
                }
            }
        }
        val targetFile = newestFile ?: return null
        return targetFile to newestEffectiveTime
    }

    fun findPendingCrashFile(context: Context): Pair<File, Long>? {
        val marker = File(context.filesDir, SEEN_MTIME_FILE)
        if (!marker.exists()) {
            writeSeenCrashMtime(context, System.currentTimeMillis())
            return null
        }
        val seenMtime = readSeenCrashMtime(context)
        return selectPendingCrashFile(collectCrashLogCandidates(context), seenMtime)
    }

    private fun hasLiveStandaloneDialog(): Boolean {
        val dlg = activeStandaloneDialog ?: return false
        val host = activeStandaloneDialogHostRef?.get()
        if (host == null || host.isFinishing || host.isDestroyed || !dlg.isShowing) {
            if (dlg.isShowing) {
                try {
                    dlg.dismiss()
                } catch (_: Throwable) {
                }
            }
            activeStandaloneDialog = null
            activeStandaloneDialogHostRef = null
            return false
        }
        return true
    }

    fun dismissFor(activity: Activity) {
        if (latestCrashCheckHostRef?.get() === activity) {
            latestCrashCheckHostRef = null
        }
        val dlg = activeStandaloneDialog ?: return
        val host = activeStandaloneDialogHostRef?.get()
        if (host === activity || host == null || host.isDestroyed) {
            activeStandaloneDialog = null
            activeStandaloneDialogHostRef = null
            if (dlg.isShowing) {
                try {
                    dlg.dismiss()
                } catch (_: Throwable) {
                }
            }
        }
    }

    fun checkAndShowPendingCrash(activity: Activity) {
        checkAndShowPendingCrashInternal(activity, retryAttempt = 0)
    }

    private fun checkAndShowPendingCrashInternal(activity: Activity, retryAttempt: Int) {
        if (activity.isFinishing || activity.isDestroyed) return
        if (hasLiveStandaloneDialog()) return
        latestCrashCheckHostRef = java.lang.ref.WeakReference(activity)
        if (!pendingCrashCheckInFlight.compareAndSet(false, true)) return

        val appCtx = activity.applicationContext
        val activityRef = java.lang.ref.WeakReference(activity)
        crashScanExecutor.execute {
            var scheduleRetry = false
            try {
                if (isGameProcessRunning(appCtx)) {
                    // Right after a native crash in :game, ActivityManager can still report
                    // the dying :game process for ~100-600ms while the launcher resumes.
                    // If a new unseen crash log already exists, retry briefly instead of dropping it.
                    if (retryAttempt < 3 && findPendingCrashFile(appCtx) != null) {
                        scheduleRetry = true
                    }
                    return@execute
                }
                val (targetFile, newestEffectiveTime) = findPendingCrashFile(appCtx) ?: return@execute
                val report = buildFromLogFile(appCtx, targetFile)
                Handler(Looper.getMainLooper()).post {
                    val primary = activityRef.get()?.takeIf { !it.isFinishing && !it.isDestroyed }
                    val host = primary ?: latestCrashCheckHostRef?.get()?.takeIf { !it.isFinishing && !it.isDestroyed }
                        ?: return@post
                    if (hasLiveStandaloneDialog()) return@post
                    val now = System.currentTimeMillis()
                    val seenMtime = readSeenCrashMtime(appCtx)
                    writeSeenCrashMtime(appCtx, maxOf(seenMtime, now, minOf(newestEffectiveTime, now + 60_000L)))
                    showReportDialog(host, report)
                }
            } catch (t: Throwable) {
                Log.w(TAG, "Background pending crash check failed", t)
            } finally {
                pendingCrashCheckInFlight.set(false)
                if (scheduleRetry) {
                    val delayMs = 400L * (retryAttempt + 1)
                    Handler(Looper.getMainLooper()).postDelayed({
                        val host = activityRef.get()?.takeIf { !it.isFinishing && !it.isDestroyed }
                            ?: latestCrashCheckHostRef?.get()?.takeIf { !it.isFinishing && !it.isDestroyed }
                            ?: return@postDelayed
                        checkAndShowPendingCrashInternal(host, retryAttempt + 1)
                    }, delayMs)
                }
            }
        }
    }

    fun selectLatestErrorLogFile(candidates: Collection<File>): File? {
        var newestFile: File? = null
        var newestEffectiveTime = Long.MIN_VALUE
        var newestMtime = Long.MIN_VALUE
        var newestLen = -1L
        for (f in candidates) {
            if (!f.isFile || f.length() <= 0L) continue
            val effective = effectiveCrashTimeMs(f)
            val mtime = f.lastModified()
            val len = f.length()
            if (newestFile == null ||
                effective > newestEffectiveTime ||
                (effective == newestEffectiveTime &&
                    (mtime > newestMtime || (mtime == newestMtime && len > newestLen)))
            ) {
                newestFile = f
                newestEffectiveTime = effective
                newestMtime = mtime
                newestLen = len
            }
        }
        return newestFile
    }

    fun findLatestErrorLogFile(context: Context): File? {
        val candidates = LinkedHashSet<File>()
        candidates.add(File(context.filesDir, LAST_ERROR_LOG_FILE))
        context.getExternalFilesDir(null)?.let { candidates.add(File(it, LAST_ERROR_LOG_FILE)) }
        candidates.addAll(collectCrashLogCandidates(context))
        return selectLatestErrorLogFile(candidates)
    }

    fun showLatestErrorLog(activity: Activity): Dialog? {
        if (activity.isFinishing || activity.isDestroyed) return null
        val latest = findLatestErrorLogFile(activity)
        if (latest == null) {
            val lctx = AppSettings.wrapThemeContext(activity)
            Toast.makeText(lctx, R.string.error_log_empty, Toast.LENGTH_SHORT).show()
            return null
        }
        val report = buildFromLogFile(activity, latest)
        return showReportDialog(activity, report)
    }

    /** Scans and parses the latest crash/error log off the UI thread before displaying the dialog. */
    fun showLatestErrorLogAsync(activity: Activity, onDialogShown: ((Dialog) -> Unit)? = null) {
        if (activity.isFinishing || activity.isDestroyed) return
        val appCtx = activity.applicationContext
        val activityRef = java.lang.ref.WeakReference(activity)
        crashScanExecutor.execute {
            val report = try {
                val latest = findLatestErrorLogFile(appCtx)
                latest?.let { buildFromLogFile(appCtx, it) }
            } catch (t: Throwable) {
                Log.w(TAG, "Failed to load latest error log", t)
                null
            }
            Handler(Looper.getMainLooper()).post {
                val host = activityRef.get() ?: return@post
                if (host.isFinishing || host.isDestroyed) return@post
                if (report == null) {
                    val lctx = AppSettings.wrapThemeContext(host)
                    Toast.makeText(lctx, R.string.error_log_empty, Toast.LENGTH_SHORT).show()
                } else {
                    val dlg = showReportDialog(host, report)
                    if (dlg != null) {
                        onDialogShown?.invoke(dlg)
                    }
                }
            }
        }
    }

    fun showFromFile(activity: Activity, file: File) {
        if (!file.isFile) return
        val report = buildFromLogFile(activity, file)
        showReportDialog(activity, report)
    }

    fun shareFromFile(activity: Activity, file: File) {
        if (!file.isFile) return
        val report = buildFromLogFile(activity, file)
        shareReport(activity, report)
    }

    fun buildFromGameMessageBox(
        context: Context,
        rawTitle: String,
        rawMessage: String,
        gameRoot: String?,
        saveDir: String?,
        hasMultipleChoices: Boolean
    ): ReportData {
        val lctx = AppSettings.wrapThemeContext(context)
        val now = System.currentTimeMillis()
        val seenMtime = readSeenCrashMtime(lctx)

        val crashCandidates = ArrayList<File>(4)
        if (!saveDir.isNullOrBlank()) {
            crashCandidates.add(File(saveDir, "crash.log"))
        }
        if (!gameRoot.isNullOrBlank()) {
            crashCandidates.add(File(gameRoot, "crash.log"))
        }
        lctx.getExternalFilesDir(null)?.let { crashCandidates.add(File(it, "crash.log")) }

        val mentionsSavedCrash = rawMessage.contains("Crash log saved to:", ignoreCase = true)
        val freshFile = crashCandidates
            .filter { it.isFile && it.length() > 0L }
            .maxByOrNull { effectiveCrashTimeMs(it) }
            ?.takeIf { f ->
                val m = effectiveCrashTimeMs(f)
                (mentionsSavedCrash && abs(now - m) < 60_000L) ||
                    (m > seenMtime && abs(now - m) < 15_000L)
            }

        val maxObservedMtime = crashCandidates
            .filter { it.isFile }
            .maxOfOrNull { minOf(effectiveCrashTimeMs(it), now + 60_000L) } ?: 0L
        writeSeenCrashMtime(lctx, maxOf(seenMtime, now + 1500L, maxObservedMtime))

        val gameTitle = resolveGameDisplayLabel(lctx, gameRoot, saveDir)

        if (freshFile != null) {
            return buildFromLogFile(lctx, freshFile, overrideGameLabel = gameTitle)
        }

        val tsHuman = formatHumanTime(now)
        val tsFile = formatFileTime(now)
        val kind = if (hasMultipleChoices || rawMessage.contains("0:", ignoreCase = false)) {
            ErrorKind.SCRIPT
        } else if (rawTitle.contains("Fatal", ignoreCase = true)) {
            ErrorKind.FATAL
        } else {
            ErrorKind.RUNTIME
        }
        val kindEn = when (kind) {
            ErrorKind.FATAL -> "FATAL ERROR"
            ErrorKind.SIGNAL -> "FATAL SIGNAL"
            ErrorKind.SCRIPT -> "SCRIPT ERROR"
            ErrorKind.RUNTIME -> "RUNTIME ERROR"
        }

        val cleanedRawMsg = stripSavedPathNotice(rawMessage).trim().ifEmpty { "Unknown runtime error" }
        val synthesized = buildString {
            append("============================================================\n")
            append("AliceHub Error Report\n")
            append("============================================================\n")
            append("Timestamp   : ").append(tsHuman).append('\n')
            append("App         : AliceHub ").append(appVersionName(lctx)).append('\n')
            append("Device      : ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL)
                .append(" · Android ").append(Build.VERSION.RELEASE)
                .append(" · SDK ").append(Build.VERSION.SDK_INT).append('\n')
            if (!gameTitle.isNullOrBlank()) {
                append("Game        : ").append(gameTitle).append('\n')
            }
            if (!gameRoot.isNullOrBlank()) {
                append("Game Root   : ").append(gameRoot).append('\n')
            }
            append("Crash Type  : ").append(kindEn).append('\n')
            append("\n[Error Details]\n")
            append(cleanedRawMsg).append('\n')
            append("============================================================\n")
        }

        val exportBytes = synthesized.toByteArray(Charsets.UTF_8).size.toLong()
        writeLastErrorLog(lctx, synthesized)
        val lineCount = synthesized.lineSequence().count().coerceAtLeast(1)
        val summary = extractSummary(cleanedRawMsg, synthesized, lctx.getString(kind.labelRes))
        val subtitle = if (!gameTitle.isNullOrBlank()) "$gameTitle · $tsHuman" else tsHuman

        return ReportData(
            kind = kind,
            subtitle = sanitizeChromeText(subtitle),
            summary = summary,
            displayLogText = synthesized.trimEnd(),
            exportText = synthesized,
            totalLines = lineCount,
            totalBytes = exportBytes,
            suggestedFileName = "AliceHub_ErrorReport_${tsFile}.txt"
        )
    }

    fun buildFromLogFile(
        context: Context,
        file: File,
        overrideGameLabel: String? = null
    ): ReportData {
        val lctx = AppSettings.wrapThemeContext(context)
        val fallbackMs = file.lastModified().takeIf { it > 0L } ?: System.currentTimeMillis()
        val rawExport = readFileTailUtf8(file, MAX_EXPORT_BYTES)
        val normalized = normalizeCrashLogText(rawExport, fallbackMs)
        val displayLog = if (normalized.length > MAX_DISPLAY_CHARS) {
            "…\n" + normalized.takeLast(MAX_DISPLAY_CHARS)
        } else {
            normalized.trimEnd()
        }

        val kind = detectErrorKind(normalized)
        val parsedTs = extractHeaderField(normalized, "Timestamp")
            ?.takeIf { it.isNotBlank() && !it.equals("unknown", ignoreCase = true) }
            ?: formatHumanTime(fallbackMs)

        val inferredGame = overrideGameLabel ?: inferGameLabelFromFileOrLog(lctx, file, normalized)
        val subtitle = if (!inferredGame.isNullOrBlank()) {
            "$inferredGame · $parsedTs"
        } else {
            parsedTs
        }

        val summary = extractSummary(null, normalized, lctx.getString(kind.labelRes))
        val totalBytes = file.length().coerceAtLeast(normalized.toByteArray(Charsets.UTF_8).size.toLong())
        val lineCount = normalized.lineSequence().count().coerceAtLeast(1)
        val fileTs = formatFileTime(fallbackMs)

        return ReportData(
            kind = kind,
            subtitle = sanitizeChromeText(subtitle),
            summary = summary,
            displayLogText = displayLog,
            exportText = normalized,
            totalLines = lineCount,
            totalBytes = totalBytes,
            suggestedFileName = "AliceHub_ErrorReport_${fileTs}.txt"
        )
    }

    fun showReportDialog(activity: Activity, report: ReportData): Dialog? {
        if (activity.isFinishing || activity.isDestroyed) return null
        activeStandaloneDialog?.let { prev ->
            if (prev.isShowing) {
                try {
                    prev.dismiss()
                } catch (_: Throwable) {
                }
            }
        }
        activeStandaloneDialog = null
        activeStandaloneDialogHostRef = null
        val uiCtx = AppSettings.wrapDialogContext(activity)
        val closeSpec = ErrorDialogButtonSpec(
            id = 0,
            label = uiCtx.getString(R.string.error_report_btn_close),
            isPrimary = true,
            isEscape = true,
            isReturnDefault = true
        )
        val dlg = createAndShowDialog(
            activity = activity,
            uiCtx = uiCtx,
            report = report,
            decisionSpecs = listOf(closeSpec),
            dangerPrimary = false,
            immersiveMatchWindow = false,
            onSelected = { _ -> },
            onDismissed = { closedDlg ->
                if (activeStandaloneDialog === closedDlg) {
                    activeStandaloneDialog = null
                    activeStandaloneDialogHostRef = null
                }
            }
        )
        if (dlg != null) {
            activeStandaloneDialog = dlg
            activeStandaloneDialogHostRef = java.lang.ref.WeakReference(activity)
        }
        return dlg
    }

    fun showInGameErrorDialog(
        activity: Activity,
        report: ReportData,
        decisionSpecs: List<ErrorDialogButtonSpec>,
        onSelected: (Int) -> Unit,
        onDismissed: () -> Unit
    ): Dialog? {
        if (activity.isFinishing || activity.isDestroyed) {
            onDismissed()
            return null
        }
        val uiCtx = AppSettings.wrapDialogContext(activity)
        val specs = decisionSpecs.ifEmpty {
            listOf(
                ErrorDialogButtonSpec(
                    id = 0,
                    label = uiCtx.getString(R.string.error_report_btn_close),
                    isPrimary = true,
                    isEscape = true,
                    isReturnDefault = true
                )
            )
        }
        return createAndShowDialog(
            activity = activity,
            uiCtx = uiCtx,
            report = report,
            decisionSpecs = specs,
            dangerPrimary = true,
            immersiveMatchWindow = true,
            onSelected = onSelected,
            onDismissed = { onDismissed() }
        )
    }

    fun startExport(activity: Activity, report: ReportData) {
        val lctx = AppSettings.wrapThemeContext(activity)
        try {
            pendingExportPayload = report.exportText
            val intent = Intent(Intent.ACTION_CREATE_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = "text/plain"
                putExtra(Intent.EXTRA_TITLE, report.suggestedFileName)
            }
            activity.startActivityForResult(intent, REQ_EXPORT_ERROR_REPORT)
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to launch SAF create document for error report", t)
            pendingExportPayload = null
            Toast.makeText(
                lctx,
                R.string.error_report_export_failed_toast,
                Toast.LENGTH_SHORT
            ).show()
        }
    }

    fun handleActivityResult(
        activity: Activity,
        requestCode: Int,
        resultCode: Int,
        data: Intent?
    ): Boolean {
        if (requestCode != REQ_EXPORT_ERROR_REPORT) return false
        val payload = pendingExportPayload
        pendingExportPayload = null
        if (resultCode != Activity.RESULT_OK || data?.data == null || payload == null) {
            return true
        }
        val destUri = data.data ?: return true
        val appCtx = activity.applicationContext
        Thread {
            val ok = try {
                AppStorage.openTruncatingOutputStream(appCtx.contentResolver, destUri)?.use { out ->
                    out.write(payload.toByteArray(Charsets.UTF_8))
                    out.flush()
                } != null
            } catch (t: Throwable) {
                Log.e(TAG, "Failed to export error report", t)
                false
            }
            Handler(Looper.getMainLooper()).post {
                val lctx = AppSettings.wrapThemeContext(appCtx)
                Toast.makeText(
                    lctx,
                    if (ok) R.string.error_report_exported_toast else R.string.error_report_export_failed_toast,
                    Toast.LENGTH_SHORT
                ).show()
            }
        }.start()
        return true
    }

    fun shareReport(activity: Activity, report: ReportData) {
        val lctx = AppSettings.wrapThemeContext(activity)
        try {
            val sharedDir = File(activity.cacheDir, ErrorReportProvider.SHARED_DIR_NAME)
            sharedDir.mkdirs()
            val cutoff = System.currentTimeMillis() - STALE_SHARE_MS
            sharedDir.listFiles()?.forEach { f ->
                if (f.isFile && f.lastModified() < cutoff) {
                    f.delete()
                }
            }
            val safeName = report.suggestedFileName
                .replace(Regex("""[^A-Za-z0-9._\-]"""), "_")
                .let { if (it.endsWith(".txt", ignoreCase = true)) it else "$it.txt" }
            val outFile = File(sharedDir, safeName)
            outFile.writeText(report.exportText, Charsets.UTF_8)

            val uri = Uri.Builder()
                .scheme("content")
                .authority(ErrorReportProvider.authorityFor(activity.packageName))
                .appendPath(outFile.name)
                .build()

            val clip = ClipData.newRawUri(outFile.name, uri)
            val sendIntent = Intent(Intent.ACTION_SEND).apply {
                type = "text/plain"
                putExtra(Intent.EXTRA_SUBJECT, outFile.name.removeSuffix(".txt"))
                putExtra(Intent.EXTRA_STREAM, uri)
                clipData = clip
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            val chooser = Intent.createChooser(
                sendIntent,
                lctx.getString(R.string.error_report_btn_share)
            ).apply {
                clipData = clip
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            activity.startActivity(chooser)
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to share error report", t)
            Toast.makeText(
                lctx,
                R.string.error_report_share_failed_toast,
                Toast.LENGTH_SHORT
            ).show()
        }
    }

    private fun createAndShowDialog(
        activity: Activity,
        uiCtx: Context,
        report: ReportData,
        decisionSpecs: List<ErrorDialogButtonSpec>,
        dangerPrimary: Boolean,
        immersiveMatchWindow: Boolean,
        onSelected: (Int) -> Unit,
        onDismissed: (Dialog) -> Unit
    ): Dialog? {
        val dialog = Dialog(activity)
        var dismissNotified = false
        fun notifyDismissOnce() {
            if (!dismissNotified) {
                dismissNotified = true
                onDismissed(dialog)
            }
        }
        if (activity.isFinishing || activity.isDestroyed) {
            notifyDismissOnce()
            return null
        }
        fun dp(v: Int): Int = UiKit.dpInt(uiCtx, v)

        val dm = uiCtx.resources.displayMetrics
        val isCompactLandscape = dm.heightPixels < dp(460)
        val isWideScreen = dm.widthPixels > dm.heightPixels

        val cardWidth = if (isWideScreen) {
            (dm.widthPixels * 0.78f).toInt()
                .coerceIn(dp(340), dp(580))
                .coerceAtMost((dm.widthPixels - dp(32)).coerceAtLeast(dp(280)))
        } else {
            (dm.widthPixels - dp(32)).coerceIn(dp(276), dp(440))
        }

        val maxLogHeight = if (isCompactLandscape) {
            (dm.heightPixels - dp(218)).coerceIn(dp(88), dp(175))
        } else {
            (dm.heightPixels * 0.35f).toInt().coerceIn(dp(150), dp(310))
        }

        val padH = if (isCompactLandscape) dp(18) else dp(20)
        val padTop = if (isCompactLandscape) dp(15) else dp(20)
        val padBottom = if (isCompactLandscape) dp(14) else dp(18)
        val sectionGap = if (isCompactLandscape) dp(10) else dp(13)

        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE)

        val keyMapping = SparseArray<Button>()
        var escapeButtonId: Int? = null
        var selectionMade = false

        val cardRadius = uiCtx.resources.getDimension(R.dimen.ui_radius_dialog)
        val dangerColor = uiCtx.getColor(R.color.tone_danger_fg)
        val cardSurface = GradientDrawable().apply {
            cornerRadius = cardRadius
            setColor(UiKit.surfaceDialogColor(uiCtx))
            setStroke(dp(1), uiCtx.getColor(R.color.ui_outline))
        }
        val topWashAlpha = if (UiKit.isNight(uiCtx)) 0x26 else 0x16
        val topWash = GradientDrawable(
            GradientDrawable.Orientation.TOP_BOTTOM,
            intArrayOf(
                UiKit.withAlpha(dangerColor, topWashAlpha),
                UiKit.withAlpha(dangerColor, 0),
                UiKit.withAlpha(dangerColor, 0)
            )
        ).apply {
            cornerRadius = cardRadius
        }

        val card = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(padH, padTop, padH, padBottom)
            elevation = dp(22).toFloat()
            background = LayerDrawable(arrayOf(cardSurface, topWash))
            clipToOutline = true
            isClickable = true
        }

        // 1. Header row: Tonal danger icon + Title/Subtitle + ErrorKind chip
        val headerRow = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }

        val badgePlateSize = if (isCompactLandscape) dp(36) else dp(40)
        val badgeIconSize = if (isCompactLandscape) dp(19) else dp(21)
        val iconBadge = View(uiCtx).apply {
            val plate = GradientDrawable().apply {
                cornerRadius = UiKit.dp(uiCtx, 12f)
                setColor(uiCtx.getColor(R.color.tone_danger_bg))
            }
            val ic = uiCtx.getDrawable(R.drawable.ic_error_report)!!.mutate().apply {
                setTint(dangerColor)
            }
            background = LayerDrawable(arrayOf(plate, ic)).apply {
                setLayerSize(1, badgeIconSize, badgeIconSize)
                setLayerGravity(1, Gravity.CENTER)
            }
        }
        headerRow.addView(iconBadge, LinearLayout.LayoutParams(badgePlateSize, badgePlateSize))

        val titleCol = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
        }
        val titleView = TextView(uiCtx).apply {
            text = uiCtx.getString(R.string.error_report_title)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, if (isCompactLandscape) 16.5f else 18f)
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(uiCtx.getColor(R.color.ui_text_primary))
            isSingleLine = true
            ellipsize = TextUtils.TruncateAt.END
        }
        titleCol.addView(titleView)

        if (report.subtitle.isNotBlank()) {
            val subView = TextView(uiCtx).apply {
                text = report.subtitle
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
                setTextColor(uiCtx.getColor(R.color.ui_text_secondary))
                isSingleLine = true
                ellipsize = TextUtils.TruncateAt.END
            }
            titleCol.addView(
                subView,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = dp(2)
                }
            )
        }

        headerRow.addView(
            titleCol,
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginStart = dp(12)
                marginEnd = dp(8)
            }
        )

        val mediumFont = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        val kindChip = TextView(uiCtx).apply {
            text = uiCtx.getString(report.kind.labelRes)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            typeface = mediumFont
            setPadding(dp(9), dp(4), dp(10), dp(4))
            isSingleLine = true
        }
        UiKit.styleChip(kindChip, UiKit.Tone.DANGER, dot = true)
        headerRow.addView(
            kindChip,
            LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        )

        card.addView(
            headerRow,
            LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        )

        // 2. Concise error summary callout banner
        if (report.summary.isNotBlank()) {
            val summaryBox = TextView(uiCtx).apply {
                text = report.summary
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
                typeface = mediumFont
                setTextColor(dangerColor)
                setLineSpacing(UiKit.dp(uiCtx, 2f), 1.12f)
                maxLines = if (isCompactLandscape) 2 else 3
                ellipsize = TextUtils.TruncateAt.END
                setPadding(dp(12), dp(8), dp(12), dp(8))
                background = GradientDrawable().apply {
                    cornerRadius = UiKit.dp(uiCtx, 12f)
                    setColor(
                        UiKit.withAlpha(
                            uiCtx.getColor(R.color.tone_danger_bg),
                            if (UiKit.isNight(uiCtx)) 0xB8 else 0xDC
                        )
                    )
                    setStroke(dp(1), UiKit.withAlpha(dangerColor, 0x2E))
                }
            }
            card.addView(
                summaryBox,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = sectionGap
                }
            )
        }

        // 3. Framed monospace diagnostic log card
        val logCard = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.VERTICAL
            background = GradientDrawable().apply {
                cornerRadius = UiKit.dp(uiCtx, 14f)
                setColor(UiKit.bgColor(uiCtx))
                setStroke(dp(1), uiCtx.getColor(R.color.ui_outline))
            }
            clipToOutline = true
        }

        val logHeader = LinearLayout(uiCtx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(12), dp(6), dp(12), dp(6))
        }
        val logTitle = TextView(uiCtx).apply {
            text = uiCtx.getString(R.string.error_report_details_label)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(uiCtx.getColor(R.color.ui_text_secondary))
        }
        val logMeta = TextView(uiCtx).apply {
            text = uiCtx.getString(
                R.string.error_report_lines_meta,
                report.totalLines,
                OnlineInstaller.formatSize(report.totalBytes).ifEmpty { "${report.totalBytes} B" }
            )
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
            setTextColor(uiCtx.getColor(R.color.ui_text_tertiary))
        }
        logHeader.addView(logTitle, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        logHeader.addView(logMeta)
        logCard.addView(logHeader)

        val logDivider = View(uiCtx).apply {
            setBackgroundColor(uiCtx.getColor(R.color.ui_divider))
        }
        logCard.addView(logDivider, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(1)))

        val logTextView = TextView(uiCtx).apply {
            text = report.displayLogText
            typeface = Typeface.MONOSPACE
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            setTextColor(uiCtx.getColor(R.color.ui_text_primary))
            setLineSpacing(UiKit.dp(uiCtx, 2f), 1.15f)
            setPadding(dp(12), dp(9), dp(12), dp(10))
            setTextIsSelectable(true)
        }

        val logScroll = object : ScrollView(uiCtx) {
            override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
                val cappedSpec = MeasureSpec.makeMeasureSpec(maxLogHeight, MeasureSpec.AT_MOST)
                super.onMeasure(widthMeasureSpec, cappedSpec)
            }
        }.apply {
            isVerticalScrollBarEnabled = true
            isScrollbarFadingEnabled = false
            addView(
                logTextView,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                )
            )
        }
        logCard.addView(
            logScroll,
            LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        )

        card.addView(
            logCard,
            LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = sectionGap
            }
        )

        // 4. Action buttons: Export + Share + Close/Decision(s)
        val btnMinH = if (isCompactLandscape) dp(38) else dp(40)

        fun buildUtilityButton(
            iconRes: Int,
            labelRes: Int,
            fgColor: Int,
            bgColor: Int,
            onClick: () -> Unit
        ): Button {
            val shape = GradientDrawable().apply {
                cornerRadius = UiKit.dp(uiCtx, 12f)
                setColor(bgColor)
            }
            val ripple = RippleDrawable(
                ColorStateList.valueOf(uiCtx.getColor(R.color.ui_ripple)),
                shape,
                null
            )
            return Button(uiCtx).apply {
                text = UiKit.iconLabel(
                    uiCtx,
                    iconRes,
                    fgColor,
                    uiCtx.getString(labelRes),
                    iconDp = 16,
                    gapDp = 5
                )
                isAllCaps = false
                isSingleLine = true
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
                typeface = mediumFont
                setTextColor(fgColor)
                gravity = Gravity.CENTER
                minWidth = 0
                minimumWidth = 0
                minHeight = btnMinH
                minimumHeight = btnMinH
                elevation = 0f
                stateListAnimator = null
                setPadding(dp(12), dp(6), dp(13), dp(6))
                background = ripple
                setOnClickListener { onClick() }
            }
        }

        val exportBtn = buildUtilityButton(
            iconRes = R.drawable.ic_export,
            labelRes = R.string.error_report_btn_export,
            fgColor = uiCtx.getColor(R.color.ui_text_primary),
            bgColor = UiKit.surfaceVariantColor(uiCtx),
            onClick = { startExport(activity, report) }
        )

        val shareBtn = buildUtilityButton(
            iconRes = R.drawable.ic_share,
            labelRes = R.string.error_report_btn_share,
            fgColor = UiKit.primaryToneFgColor(uiCtx),
            bgColor = UiKit.primaryToneBgColor(uiCtx),
            onClick = { shareReport(activity, report) }
        )

        fun buildDecisionButton(spec: ErrorDialogButtonSpec): Button {
            return Button(uiCtx).apply {
                text = spec.label
                isAllCaps = false
                isSingleLine = true
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
                typeface = mediumFont
                gravity = Gravity.CENTER
                minWidth = dp(68)
                minimumWidth = dp(68)
                minHeight = btnMinH
                minimumHeight = btnMinH
                elevation = 0f
                stateListAnimator = null
                setPadding(dp(15), dp(6), dp(15), dp(6))
                if (spec.isPrimary) {
                    if (dangerPrimary) {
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
                    if (!selectionMade) {
                        selectionMade = true
                        onSelected(spec.id)
                    }
                    if (!activity.isDestroyed && dialog.isShowing) {
                        try {
                            dialog.dismiss()
                        } catch (_: Throwable) {
                            notifyDismissOnce()
                        }
                    } else {
                        notifyDismissOnce()
                    }
                }
            }.also { btn ->
                if (spec.isReturnDefault || spec.isPrimary) {
                    keyMapping.put(KeyEvent.KEYCODE_ENTER, btn)
                    keyMapping.put(KeyEvent.KEYCODE_NUMPAD_ENTER, btn)
                }
                if (spec.isEscape) {
                    escapeButtonId = spec.id
                    keyMapping.put(KeyEvent.KEYCODE_ESCAPE, btn)
                    keyMapping.put(KeyEvent.KEYCODE_BACK, btn)
                }
            }
        }

        val stackRows = decisionSpecs.size >= 2 && cardWidth < dp(410)
        if (stackRows) {
            val topToolsRow = LinearLayout(uiCtx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }
            topToolsRow.addView(
                exportBtn,
                LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
            )
            topToolsRow.addView(
                shareBtn,
                LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                    marginStart = dp(8)
                }
            )
            card.addView(
                topToolsRow,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = sectionGap + dp(2)
                }
            )

            val bottomDecisionRow = LinearLayout(uiCtx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }
            decisionSpecs.forEachIndexed { idx, spec ->
                val btn = buildDecisionButton(spec)
                bottomDecisionRow.addView(
                    btn,
                    LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                        if (idx > 0) marginStart = dp(8)
                    }
                )
            }
            card.addView(
                bottomDecisionRow,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = dp(8)
                }
            )
        } else {
            val actionRow = LinearLayout(uiCtx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }
            actionRow.addView(
                exportBtn,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                )
            )
            actionRow.addView(
                shareBtn,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    marginStart = dp(8)
                }
            )
            actionRow.addView(
                Space(uiCtx),
                LinearLayout.LayoutParams(0, dp(1), 1f)
            )
            decisionSpecs.forEachIndexed { idx, spec ->
                val btn = buildDecisionButton(spec)
                actionRow.addView(
                    btn,
                    LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    ).apply {
                        marginStart = if (idx == 0) dp(10) else dp(8)
                    }
                )
            }
            card.addView(
                actionRow,
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = sectionGap + dp(2)
                }
            )
        }

        val backdrop = FrameLayout(activity).apply {
            setOnClickListener {
                val escId = escapeButtonId
                if (escId != null && !selectionMade) {
                    selectionMade = true
                    onSelected(escId)
                    if (!activity.isDestroyed && dialog.isShowing) {
                        try {
                            dialog.dismiss()
                        } catch (_: Throwable) {
                            notifyDismissOnce()
                        }
                    } else {
                        notifyDismissOnce()
                    }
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
                onSelected(escId)
            }
        }
        dialog.setOnDismissListener {
            notifyDismissOnce()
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
            setDimAmount(0.58f)
            addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND)
            if (immersiveMatchWindow) {
                addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE)
            }
        }

        card.alpha = 0f
        card.scaleX = 0.96f
        card.scaleY = 0.96f

        if (activity.isFinishing || activity.isDestroyed) {
            notifyDismissOnce()
            return null
        }
        try {
            HighRefreshRate.apply(dialog)
            dialog.show()
        } catch (e: WindowManager.BadTokenException) {
            Log.w(TAG, "Cannot show error report dialog: invalid window token", e)
            notifyDismissOnce()
            return null
        } catch (e: Exception) {
            Log.w(TAG, "Failed to show error report dialog", e)
            notifyDismissOnce()
            return null
        }

        if (immersiveMatchWindow) {
            dialog.window?.let { dlgWin ->
                @Suppress("DEPRECATION")
                dlgWin.decorView.systemUiVisibility = activity.window.decorView.systemUiVisibility
                dlgWin.clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE)
            }
        }

        card.animate()
            .alpha(1f)
            .scaleX(1f)
            .scaleY(1f)
            .setDuration(160L)
            .setInterpolator(DecelerateInterpolator())
            .start()

        return dialog
    }

    private fun writeJvmCrashLog(context: Context, thread: Thread, throwable: Throwable) {
        val now = System.currentTimeMillis()
        val tsHuman = formatHumanTime(now)
        val sw = StringWriter()
        throwable.printStackTrace(PrintWriter(sw))
        val procName = currentProcessName(context)
        val report = buildString {
            append("============================================================\n")
            append("AliceHub Crash Report\n")
            append("============================================================\n")
            append("Timestamp   : ").append(tsHuman).append('\n')
            append("App         : AliceHub ").append(appVersionName(context)).append('\n')
            append("Process     : ").append(procName).append(" · PID ").append(Process.myPid()).append('\n')
            append("Thread      : ").append(thread.name).append('\n')
            append("Device      : ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL)
                .append(" · Android ").append(Build.VERSION.RELEASE)
                .append(" · SDK ").append(Build.VERSION.SDK_INT).append('\n')
            append("Crash Type  : UNCAUGHT EXCEPTION\n")
            append("Exception   : ").append(throwable.javaClass.name)
            val msg = throwable.message?.trim()
            if (!msg.isNullOrEmpty()) {
                append(" - ").append(msg)
            }
            append("\n\n[JVM Stack Trace]\n")
            append(sw.toString().trimEnd()).append('\n')
            append("============================================================\n\n")
        }
        val bytes = report.toByteArray(Charsets.UTF_8)
        try {
            File(context.filesDir, "crash.log").writeBytes(bytes)
            File(context.filesDir, "crash_history.log").appendBytes(bytes)
        } catch (_: Throwable) {
        }
        try {
            context.getExternalFilesDir(null)?.let { ext ->
                File(ext, "crash.log").writeBytes(bytes)
                File(ext, "crash_history.log").appendBytes(bytes)
            }
        } catch (_: Throwable) {
        }
    }

    private fun appVersionName(context: Context): String {
        return try {
            @Suppress("DEPRECATION")
            context.packageManager.getPackageInfo(context.packageName, 0)?.versionName?.takeIf { it.isNotBlank() }
                ?: "unknown"
        } catch (_: Throwable) {
            "unknown"
        }
    }

    private fun currentProcessName(context: Context): String {
        if (Build.VERSION.SDK_INT >= 28) {
            return android.app.Application.getProcessName()
        }
        val myPid = Process.myPid()
        val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        return am?.runningAppProcesses?.firstOrNull { it.pid == myPid }?.processName
            ?: context.packageName
    }

    fun recordOnlineInstallError(
        context: Context,
        targetGameId: String?,
        cdnBaseUrl: String?,
        storageDir: File?,
        stagingDir: File?,
        throwable: Throwable
    ) {
        try {
            val appCtx = context.applicationContext ?: context
            val lctx = AppSettings.wrapThemeContext(appCtx)
            val now = System.currentTimeMillis()
            val tsHuman = formatHumanTime(now)
            val gameTitle = targetGameId?.takeIf { it.isNotBlank() }?.let { gid ->
                runCatching { GameCatalog.descriptorFor(lctx, gid).title }.getOrNull()
            }
            val sw = StringWriter()
            throwable.printStackTrace(PrintWriter(sw))
            val stagingSummary = runCatching {
                stagingDir?.takeIf { it.isDirectory }?.let { dir ->
                    val all = dir.listFiles()?.sortedBy { it.name }.orEmpty()
                    var partCount = 0
                    var scanned = 0
                    for (f in dir.walkTopDown()) {
                        if (++scanned > 512) break
                        if (f.isFile && f.name.endsWith(".part")) partCount++
                    }
                    val shown = all.take(32).joinToString(", ") { f ->
                        if (f.isDirectory) "${f.name}/" else "${f.name} (${f.length()} B)"
                    }
                    val suffix = if (all.size > 32) ", ... (+${all.size - 32} more)" else ""
                    val partNote = if (scanned > 512) "$partCount+" else partCount.toString()
                    "entries=${all.size}, partFiles=$partNote: $shown$suffix"
                }
            }.getOrNull()
            val availBytes = runCatching {
                val statTarget = storageDir?.takeIf { it.exists() } ?: appCtx.filesDir
                android.os.StatFs(statTarget.path).availableBytes
            }.getOrNull()
            val report = buildString {
                append("============================================================\n")
                append("AliceHub Error Report\n")
                append("============================================================\n")
                append("Timestamp   : ").append(tsHuman).append('\n')
                append("App         : AliceHub ").append(appVersionName(lctx)).append('\n')
                append("Device      : ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL)
                    .append(" · Android ").append(Build.VERSION.RELEASE)
                    .append(" · SDK ").append(Build.VERSION.SDK_INT).append('\n')
                if (!gameTitle.isNullOrBlank()) {
                    append("Game        : ").append(gameTitle).append('\n')
                }
                if (!targetGameId.isNullOrBlank()) {
                    append("Game ID     : ").append(targetGameId).append('\n')
                }
                if (!cdnBaseUrl.isNullOrBlank()) {
                    append("Source URL  : ").append(cdnBaseUrl).append('\n')
                }
                if (storageDir != null) {
                    append("Storage Dir : ").append(storageDir.absolutePath).append('\n')
                }
                if (stagingDir != null) {
                    append("Staging Dir : ").append(stagingDir.absolutePath)
                        .append(" (exists=").append(stagingDir.exists()).append(")\n")
                }
                if (availBytes != null) {
                    append("Free Space  : ").append(OnlineInstaller.formatSize(availBytes))
                        .append(" (").append(availBytes).append(" B)\n")
                }
                append("Concurrency : ").append(AppSettings.getDownloadConcurrency(lctx)).append('\n')
                append("Crash Type  : ONLINE INSTALL ERROR\n")
                append("Exception   : ").append(throwable.javaClass.name)
                val msg = throwable.message?.trim()
                if (!msg.isNullOrEmpty()) {
                    append(" - ").append(msg)
                }
                append('\n')
                if (!stagingSummary.isNullOrEmpty()) {
                    append("\n[Staging Contents]\n")
                    append(stagingSummary).append('\n')
                }
                append("\n[JVM Stack Trace]\n")
                append(sw.toString().trimEnd()).append('\n')
                append("============================================================\n")
            }
            writeLastErrorLog(appCtx, report)
        } catch (_: Throwable) {
        }
    }

    /**
     * Builds an in-memory synthetic error report for testing the report viewer/export UI
     * without overwriting any real persisted `last_error.log`.
     */
    fun buildDeveloperTestReport(context: Context): ReportData {
        val appCtx = context.applicationContext ?: context
        val lctx = AppSettings.wrapThemeContext(appCtx)
        val now = System.currentTimeMillis()
        val tsHuman = formatHumanTime(now)
        val report = buildString {
            append("============================================================\n")
            append("AliceHub Error Report (Developer Test)\n")
            append("============================================================\n")
            append("Timestamp   : ").append(tsHuman).append('\n')
            append("App         : AliceHub ").append(appVersionName(lctx)).append('\n')
            append("Device      : ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL)
                .append(" · Android ").append(Build.VERSION.RELEASE)
                .append(" · SDK ").append(Build.VERSION.SDK_INT).append('\n')
            append("Process     : ").append(currentProcessName(appCtx))
                .append(" (pid=").append(Process.myPid()).append(")\n")
            append("Crash Type  : DEVELOPER DIAGNOSTIC TEST\n")
            append("Error       : Synthetic test error generated from Developer Settings\n")
            append("============================================================\n")
        }
        DeveloperLogger.logIfEnabled(appCtx, "ErrorReportKit", "INFO", "Generated synthetic test error report")
        return DeveloperLogger.buildReportData(
            kind = ErrorKind.RUNTIME,
            subtitle = "DEVELOPER DIAGNOSTIC TEST",
            summary = "Synthetic test error generated from Developer Settings",
            fullText = report,
            filePrefix = "AliceHub_TestError"
        )
    }

    private fun writeLastErrorLog(context: Context, text: String) {
        val bytes = text.toByteArray(Charsets.UTF_8)
        try {
            val target = File(context.filesDir, LAST_ERROR_LOG_FILE)
            val tmp = File(context.filesDir, "$LAST_ERROR_LOG_FILE.tmp")
            tmp.writeBytes(bytes)
            if (!tmp.renameTo(target)) {
                target.writeBytes(bytes)
                tmp.delete()
            }
        } catch (_: Throwable) {
        }
    }

    private fun collectCrashLogCandidates(context: Context): List<File> {
        val out = LinkedHashSet<File>()
        out.add(File(context.filesDir, "crash.log"))
        context.getExternalFilesDir(null)?.let { out.add(File(it, "crash.log")) }
        AppStorage.publicRoot(context)?.let { out.add(File(it, "crash.log")) }
        for (savesRoot in AppStorage.saveRoots(context)) {
            savesRoot.listFiles()?.forEach { sub ->
                if (sub.isDirectory && !sub.name.startsWith(".")) {
                    out.add(File(sub, "crash.log"))
                }
            }
        }
        AppStorage.gameRoots(context).forEach { ext ->
            out.add(File(ext, "crash.log"))
            ext.listFiles()?.forEach { sub ->
                if (sub.isDirectory && !sub.name.startsWith(".")) {
                    out.add(File(sub, "crash.log"))
                }
            }
        }
        return out.toList()
    }

    private fun readSeenCrashMtime(context: Context): Long {
        return try {
            val f = File(context.filesDir, SEEN_MTIME_FILE)
            if (f.isFile) f.readText(Charsets.UTF_8).trim().toLongOrNull() ?: 0L else 0L
        } catch (_: Throwable) {
            0L
        }
    }

    private fun writeSeenCrashMtime(context: Context, mtime: Long) {
        try {
            File(context.filesDir, SEEN_MTIME_FILE).writeText(mtime.toString(), Charsets.UTF_8)
        } catch (_: Throwable) {
        }
    }

    private fun readFileHeadUtf8(file: File, maxBytes: Int): String {
        return try {
            val len = file.length()
            if (len <= 0L) return ""
            val toRead = minOf(len, maxBytes.toLong()).toInt()
            val buf = ByteArray(toRead)
            RandomAccessFile(file, "r").use { raf ->
                var off = 0
                while (off < toRead) {
                    val n = raf.read(buf, off, toRead - off)
                    if (n <= 0) break
                    off += n
                }
                String(buf, 0, off, Charsets.UTF_8)
            }
        } catch (_: Throwable) {
            ""
        }
    }

    private fun readFileTailUtf8(file: File, maxBytes: Int): String {
        return try {
            val len = file.length()
            if (len <= maxBytes) {
                file.readText(Charsets.UTF_8)
            } else {
                RandomAccessFile(file, "r").use { raf ->
                    val start = len - maxBytes
                    raf.seek(start)
                    val buf = ByteArray(maxBytes)
                    raf.readFully(buf)
                    val text = String(buf, Charsets.UTF_8)
                    val firstNewline = text.indexOf('\n')
                    if (firstNewline in 0..256) text.substring(firstNewline + 1) else text
                }
            }
        } catch (_: Throwable) {
            ""
        }
    }

    private fun normalizeCrashLogText(raw: String, fallbackTimeMs: Long): String {
        if (raw.isBlank()) return "AliceHub Crash Report\nTimestamp   : ${formatHumanTime(fallbackTimeMs)}\n"
        val cleaned = raw
            .replace("\r\n", "\n")
            .replace("XSystem4 Crash Report", "AliceHub Crash Report")
        return epochLineRegex.replace(cleaned) { m ->
            val prefix = m.groupValues[1]
            val sec = m.groupValues[2].toLongOrNull()
            val formatted = if (sec != null && sec > 0L) {
                formatHumanTime(sec * 1000L)
            } else {
                formatHumanTime(fallbackTimeMs)
            }
            "$prefix$formatted"
        }
    }

    private fun detectErrorKind(text: String): ErrorKind {
        return when {
            text.contains("Crash Type  : FATAL SIGNAL", ignoreCase = true) ||
                text.contains("Crash Type  : UNCAUGHT EXCEPTION", ignoreCase = true) ||
                text.contains("Signal      :", ignoreCase = true) -> ErrorKind.SIGNAL
            text.contains("Crash Type  : FATAL ERROR", ignoreCase = true) -> ErrorKind.FATAL
            text.contains("Crash Type  : SCRIPT ERROR", ignoreCase = true) -> ErrorKind.SCRIPT
            text.contains("[VM Call Stack]", ignoreCase = true) -> ErrorKind.SCRIPT
            else -> ErrorKind.RUNTIME
        }
    }

    private fun extractHeaderField(text: String, fieldName: String): String? {
        val prefix = fieldName.lowercase(Locale.ROOT)
        for (line in text.lineSequence().take(24)) {
            val colon = line.indexOf(':')
            if (colon <= 0) continue
            val key = line.substring(0, colon).trim().lowercase(Locale.ROOT)
            if (key == prefix) {
                return line.substring(colon + 1).trim()
            }
        }
        return null
    }

    private fun stripSavedPathNotice(raw: String): String {
        val lines = raw.replace("\r\n", "\n").lines()
        val out = ArrayList<String>(lines.size)
        var skipNextPath = false
        for (line in lines) {
            val trimmed = line.trim()
            if (trimmed.equals("Crash log saved to:", ignoreCase = true)) {
                skipNextPath = true
                continue
            }
            if (skipNextPath) {
                skipNextPath = false
                if (trimmed.startsWith("/") || trimmed.endsWith(".log", ignoreCase = true)) {
                    continue
                }
            }
            out.add(line)
        }
        return out.joinToString("\n")
    }

    private val reportHeaderKeys = setOf(
        "timestamp",
        "engine",
        "platform",
        "app",
        "process",
        "thread",
        "device",
        "game",
        "game id",
        "game root",
        "source url",
        "storage dir",
        "staging dir",
        "free space",
        "concurrency",
        "pid",
        "crash type"
    )

    private fun isReportHeaderLine(line: String): Boolean {
        val colon = line.indexOf(':')
        if (colon <= 0) return false
        val key = line.substring(0, colon).trim().lowercase(Locale.ROOT)
        return key in reportHeaderKeys
    }

    private fun extractSummary(
        directMessage: String?,
        fullLog: String,
        fallbackLabel: String
    ): String {
        extractHeaderField(fullLog, "Error")?.takeIf { it.isNotBlank() }?.let { err ->
            return sanitizeChromeText(err)
        }
        extractHeaderField(fullLog, "Exception")?.takeIf { it.isNotBlank() }?.let { exc ->
            return sanitizeChromeText(exc)
        }
        extractHeaderField(fullLog, "Signal")?.takeIf { it.isNotBlank() }?.let { sig ->
            val fault = extractHeaderField(fullLog, "Fault Addr")?.takeIf { it.isNotBlank() }
            val combined = if (fault != null) "Signal $sig · $fault" else "Signal $sig"
            return sanitizeChromeText(combined)
        }
        val source = directMessage?.takeIf { it.isNotBlank() } ?: fullLog
        val candidate = source.lineSequence()
            .map { it.trim() }
            .firstOrNull { line ->
                line.isNotEmpty() &&
                    !line.startsWith("===") &&
                    !line.startsWith("[") &&
                    !line.equals("AliceHub Crash Report", ignoreCase = true) &&
                    !line.equals("AliceHub Error Report", ignoreCase = true) &&
                    !isReportHeaderLine(line)
            }
        return sanitizeChromeText(candidate ?: fallbackLabel)
    }

    private fun resolveGameDisplayLabel(
        context: Context,
        gameRoot: String?,
        saveDir: String?
    ): String? {
        val gDir = gameRoot?.takeIf { it.isNotBlank() }?.let { File(it) }
        val sDir = saveDir?.takeIf { it.isNotBlank() }?.let { File(it) }
        val dirName = gDir?.name ?: sDir?.name ?: return null
        val gid = GameCatalog.classifyDirectory(
            gameDir = gDir,
            dirName = dirName,
            saveDir = sDir,
            displayName = dirName
        )
        return GameCatalog.descriptorFor(context, gid).title
    }

    private fun inferGameLabelFromFileOrLog(
        context: Context,
        file: File,
        logText: String
    ): String? {
        extractHeaderField(logText, "Game")?.takeIf { it.isNotBlank() }?.let { return it }
        val parent = file.parentFile
        if (parent != null &&
            parent.name != "files" &&
            parent.name != "saves" &&
            parent.name != "games" &&
            !parent.name.equals("AliceHub", ignoreCase = true) &&
            !parent.name.startsWith(".")
        ) {
            val isSaveFolder = parent.parentFile?.name == "saves"
            val gid = GameCatalog.classifyDirectory(
                gameDir = if (isSaveFolder) null else parent,
                dirName = parent.name,
                saveDir = if (isSaveFolder) parent else null,
                displayName = parent.name
            )
            return GameCatalog.descriptorFor(context, gid).title
        }
        val lower = logText.lowercase(Locale.ROOT)
        return when {
            lower.contains("rance10") || lower.contains("兰斯10") ->
                context.getString(R.string.game_rance10_title)
            GameCatalog.isRance41Alias(lower) ->
                context.getString(R.string.game_rance41_title)
            GameCatalog.isRance42Alias(lower) ->
                context.getString(R.string.game_rance42_title)
            GameCatalog.isRance04Alias(lower) ->
                context.getString(R.string.game_rance04_title)
            GameCatalog.isRance5dAlias(lower) ->
                context.getString(R.string.game_rance5d_title)
            GameCatalog.isRance6AfterAlias(lower) ->
                context.getString(R.string.game_rance6after_title)
            GameCatalog.isRance06Alias(lower) ->
                context.getString(R.string.game_rance06_title)
            GameCatalog.isGalzooAlias(lower) ->
                context.getString(R.string.game_galzoo_title)
            lower.contains("dohnadohna") || lower.contains("多娜多娜") ->
                context.getString(R.string.game_dohnadohna_title)
            GameCatalog.isEvenicle2RanceAlias(lower) ->
                context.getString(R.string.game_evenicle2rance_title)
            GameCatalog.isEvenicle2Alias(lower) ->
                context.getString(R.string.game_evenicle2_title)
            GameCatalog.isEvenicleRanceAlias(lower) ->
                context.getString(R.string.game_eveniclerance_title)
            GameCatalog.isEvenicleGaidenAlias(lower) ->
                context.getString(R.string.game_eveniclegaiden_title)
            GameCatalog.isEscalayerRebootAlias(lower) ->
                context.getString(R.string.game_escalayer_reboot_title)
            GameCatalog.isIxsealAlias(lower) ->
                context.getString(R.string.game_ixseal_title)
            GameCatalog.isHarukaVsEscaAlias(lower) ->
                context.getString(R.string.game_harukavsesca_title)
            GameCatalog.isHarukaNinjaAlias(lower) ->
                context.getString(R.string.game_harukaninja_title)
            GameCatalog.isHarukaAlias(lower) ->
                context.getString(R.string.game_haruka_title)
            GameCatalog.isTsumamigui3JunAlias(lower) ->
                context.getString(R.string.game_tsumamigui3jun_title)
            GameCatalog.isTsumamigui3NtrAlias(lower) ->
                context.getString(R.string.game_tsumamigui3ntr_title)
            GameCatalog.isTsumamigui3Alias(lower) ->
                context.getString(R.string.game_tsumamigui3_title)
            GameCatalog.isTsumamigui2Alias(lower) ->
                context.getString(R.string.game_tsumamigui2_title)
            GameCatalog.isTsumamiguiAlias(lower) ->
                context.getString(R.string.game_tsumamigui_title)
            GameCatalog.isTsumashiboriAlias(lower) ->
                context.getString(R.string.game_tsumashibori_title)
            GameCatalog.isDaibanchouGaidenAlias(lower) ->
                context.getString(R.string.game_daibanchougaiden_title)
            GameCatalog.isDaibanchouAlias(lower) ->
                context.getString(R.string.game_daibanchou_title)
            GameCatalog.isDaiteikokuAlias(lower) ->
                context.getString(R.string.game_daiteikoku_title)
            GameCatalog.isKaeruAliceAlias(lower) ->
                context.getString(R.string.game_kaerualice_title)
            GameCatalog.isKaerunyoAlias(lower) ->
                context.getString(R.string.game_kaerunyo_title)
            GameCatalog.isAtlachnachaAlias(lower) ->
                context.getString(R.string.game_atlachnacha_title)
            GameCatalog.isReishikiAlias(lower) ->
                context.getString(R.string.game_reishiki_title)
            GameCatalog.isHaruurareAlias(lower) ->
                context.getString(R.string.game_haruurare_title)
            GameCatalog.isOkusamaJunAlias(lower) ->
                context.getString(R.string.game_okusamajun_title)
            GameCatalog.isOkusamaNtrAlias(lower) ->
                context.getString(R.string.game_okusamantr_title)
            GameCatalog.isWaidonyoAlias(lower) ->
                context.getString(R.string.game_waidonyo_title)
            GameCatalog.isYakata456Alias(lower) ->
                context.getString(R.string.game_yakata456_title)
            GameCatalog.isYakata3Alias(lower) ->
                context.getString(R.string.game_yakata3_title)
            GameCatalog.isYakata2Alias(lower) ->
                context.getString(R.string.game_yakata2_title)
            GameCatalog.isYakata1Alias(lower) ->
                context.getString(R.string.game_yakata1_title)
            GameCatalog.isKoreDpsAlias(lower) ->
                context.getString(R.string.game_koredps_title)
            GameCatalog.isDpsAllAlias(lower) ->
                context.getString(R.string.game_dpsall_title)
            GameCatalog.isSdpsTonoAlias(lower) ->
                context.getString(R.string.game_sdpstono_title)
            GameCatalog.isSdpsKaizokuAlias(lower) ->
                context.getString(R.string.game_sdpskaizoku_title)
            GameCatalog.isSdpsMariaAlias(lower) ->
                context.getString(R.string.game_sdpsmaria_title)
            GameCatalog.isDpsAlias(lower) ->
                context.getString(R.string.game_dps_title)
            GameCatalog.isToushin3Alias(lower) ->
                context.getString(R.string.game_toushin3_title)
            GameCatalog.isToushin2SpAlias(lower) ->
                context.getString(R.string.game_toushin2sp_title)
            GameCatalog.isToushin2Alias(lower) ->
                context.getString(R.string.game_toushin2_title)
            GameCatalog.isToushin1Alias(lower) ->
                context.getString(R.string.game_toushin1_title)
            GameCatalog.isOyakorankanAlias(lower) ->
                context.getString(R.string.game_oyakorankan_title)
            GameCatalog.isYorugakuruAlias(lower) ->
                context.getString(R.string.game_yorugakuru_title)
            GameCatalog.isRance1DigestAlias(lower) ->
                context.getString(R.string.game_rance1digest_title)
            GameCatalog.isMamanAlias(lower) ->
                context.getString(R.string.game_maman_title)
            GameCatalog.isHaharanmanAlias(lower) ->
                context.getString(R.string.game_haharanman_title)
            GameCatalog.isDiaboliqueAlias(lower) ->
                context.getString(R.string.game_diabolique_title)
            GameCatalog.isGakuenKingExAlias(lower) ->
                context.getString(R.string.game_gakuenkingex_title)
            GameCatalog.isGakuenKingAlias(lower) ->
                context.getString(R.string.game_gakuenking_title)
            GameCatalog.isOudouYuushaAlias(lower) ->
                context.getString(R.string.game_oudouyuusha_title)
            GameCatalog.isDarcrowsAlias(lower) ->
                context.getString(R.string.game_darcrows_title)
            GameCatalog.isIkusaMikoAlias(lower) ->
                context.getString(R.string.game_ikusamiko_title)
            GameCatalog.isOnlyYouReCrossAlias(lower) ->
                context.getString(R.string.game_onlyyourecross_title)
            GameCatalog.isOnlyYouAlias(lower) ->
                context.getString(R.string.game_onlyyou_title)
            GameCatalog.isSanbikiAlias(lower) ->
                context.getString(R.string.game_sanbiki_title)
            GameCatalog.isPersiomAlias(lower) ->
                context.getString(R.string.game_persiom_title)
            GameCatalog.isSeeInAoAlias(lower) ->
                context.getString(R.string.game_seeinao_title)
            GameCatalog.isHushabyAlias(lower) ->
                context.getString(R.string.game_hushaby_title)
            GameCatalog.isAyumiLiveAlias(lower) ->
                context.getString(R.string.game_ayumilive_title)
            GameCatalog.isAyumiHintAlias(lower) ->
                context.getString(R.string.game_ayumihint_title)
            GameCatalog.isAyumiAlias(lower) ->
                context.getString(R.string.game_ayumi_title)
            GameCatalog.isCielClaireAlias(lower) ->
                context.getString(R.string.game_cielclaire_title)
            GameCatalog.isNightDemonAlias(lower) ->
                context.getString(R.string.game_nightdemon_title)
            GameCatalog.isKatsumiAlias(lower) ->
                context.getString(R.string.game_katsumi_title)
            GameCatalog.isDrStopAlias(lower) ->
                context.getString(R.string.game_drstop_title)
            GameCatalog.isProstudentGoodAlias(lower) ->
                context.getString(R.string.game_prostudentgood_title)
            GameCatalog.isProgOmakeAlias(lower) ->
                context.getString(R.string.game_progomake_title)
            GameCatalog.isProstudentGAlias(lower) ->
                context.getString(R.string.game_prostudentg_title)
            GameCatalog.isPascha3Alias(lower) ->
                context.getString(R.string.game_pascha3_title)
            GameCatalog.isPaschaCppAlias(lower) ->
                context.getString(R.string.game_paschacpp_title)
            GameCatalog.isPastelChime2Alias(lower) ->
                context.getString(R.string.game_pastelchime2_title)
            GameCatalog.isPastelChimeAlias(lower) ->
                context.getString(R.string.game_pastelchime_title)
            GameCatalog.isDalkGaidenAlias(lower) ->
                context.getString(R.string.game_dalkgaiden_title)
            GameCatalog.isDalkAlias(lower) ->
                context.getString(R.string.game_dalk_title)
            GameCatalog.isNingenGariAlias(lower) ->
                context.getString(R.string.game_ningengari_title)
            GameCatalog.isMamatotoAlias(lower) ->
                context.getString(R.string.game_mamatoto_title)
            GameCatalog.isMamorigamiAlias(lower) ->
                context.getString(R.string.game_mamorigami_title)
            GameCatalog.isAmbivalenzAlias(lower) ->
                context.getString(R.string.game_ambivalenz_title)
            GameCatalog.isFunnyBeeAlias(lower) ->
                context.getString(R.string.game_funnybee_title)
            GameCatalog.isMugenHouyouAlias(lower) ->
                context.getString(R.string.game_mugenhouyou_title)
            GameCatalog.isOtomeSenkiAlias(lower) ->
                context.getString(R.string.game_otomesenki_title)
            GameCatalog.isGakuenHyouryuu2Alias(lower) ->
                context.getString(R.string.game_gakuenhyouryuu2_title)
            GameCatalog.isGakuenHyouryuuAlias(lower) ->
                context.getString(R.string.game_gakuenhyouryuu_title)
            GameCatalog.isMaidNoSusumeAlias(lower) ->
                context.getString(R.string.game_maidnosusume_title)
            GameCatalog.isMamanyonyoAlias(lower) ->
                context.getString(R.string.game_mamanyonyo_title)
            GameCatalog.isMajoNoShokuzaiAlias(lower) ->
                context.getString(R.string.game_majonoshokuzai_title)
            GameCatalog.isSabotenAlias(lower) ->
                context.getString(R.string.game_saboten_title)
            GameCatalog.isDoubleSenseiAlias(lower) ->
                context.getString(R.string.game_doublesensei_title)
            GameCatalog.isOjousamaAlias(lower) ->
                context.getString(R.string.game_ojousama_title)
            GameCatalog.isEdoranzeAlias(lower) ->
                context.getString(R.string.game_edoranze_title)
            GameCatalog.isVanishPalmAlias(lower) ->
                context.getString(R.string.game_vanishpalm_title)
            GameCatalog.isVanishAlias(lower) ->
                context.getString(R.string.game_vanish_title)
            GameCatalog.isHokenshitsuAlias(lower) ->
                context.getString(R.string.game_hokenshitsu_title)
            GameCatalog.isKamunagaraAlias(lower) ->
                context.getString(R.string.game_kamunagara_title)
            GameCatalog.isErumeiWakareAlias(lower) ->
                context.getString(R.string.game_erumeiwakare_title)
            GameCatalog.isErumeiFlowerAlias(lower) ->
                context.getString(R.string.game_erumeiflower_title)
            GameCatalog.isManana1Alias(lower) ->
                context.getString(R.string.game_manana1_title)
            GameCatalog.isManana2Alias(lower) ->
                context.getString(R.string.game_manana2_title)
            GameCatalog.isManana3Alias(lower) ->
                context.getString(R.string.game_manana3_title)
            GameCatalog.isManana4Alias(lower) ->
                context.getString(R.string.game_manana4_title)
            GameCatalog.isManana5Alias(lower) ->
                context.getString(R.string.game_manana5_title)
            GameCatalog.isTsumaSakuraAlias(lower) ->
                context.getString(R.string.game_tsumasakura_title)
            GameCatalog.isShamansSanctuaryAlias(lower) ->
                context.getString(R.string.game_shamanssanctuary_title)
            GameCatalog.isAliveZAlias(lower) ->
                context.getString(R.string.game_alivez_title)
            GameCatalog.isDungeonsDollsAlias(lower) ->
                context.getString(R.string.game_dungeonsdolls_title)
            GameCatalog.isSuzumiyaAlias(lower) ->
                context.getString(R.string.game_suzumiya_title)
            GameCatalog.isShimaimaAlias(lower) ->
                context.getString(R.string.game_shimaima_title)
            GameCatalog.isCosplayLemonAlias(lower) ->
                context.getString(R.string.game_cosplaylemon_title)
            GameCatalog.isWhipHoneyAlias(lower) ->
                context.getString(R.string.game_whiphoney_title)
            GameCatalog.isOnimusuAlias(lower) ->
                context.getString(R.string.game_onimusu_title)
            GameCatalog.isProGrxAlias(lower) ->
                context.getString(R.string.game_progrx_title)
            GameCatalog.isDpsVerNAlias(lower) ->
                context.getString(R.string.game_dpsvern_title)
            GameCatalog.isSukiironoAlias(lower) ->
                context.getString(R.string.game_sukiirono_title)
            GameCatalog.isGirlsAlias(lower) ->
                context.getString(R.string.game_girls_title)
            GameCatalog.isDebutAlias(lower) ->
                context.getString(R.string.game_debut_title)
            GameCatalog.isMeganeAlias(lower) ->
                context.getString(R.string.game_megane_title)
            GameCatalog.isRachelSakuraAlias(lower) ->
                context.getString(R.string.game_rachelsakura_title)
            GameCatalog.isSabakuNikaAlias(lower) ->
                context.getString(R.string.game_sabakunika_title)
            GameCatalog.isBladeBridersAlias(lower) ->
                context.getString(R.string.game_bladebriders_title)
            GameCatalog.isDorapekoAlias(lower) ->
                context.getString(R.string.game_dorapeko_title)
            GameCatalog.isHaniwaPetitAlias(lower) ->
                context.getString(R.string.game_haniwapetit_title)
            GameCatalog.isUmiNiOchiteAlias(lower) ->
                context.getString(R.string.game_uminiochite_title)
            GameCatalog.isYouseiAlias(lower) ->
                context.getString(R.string.game_yousei_title)
            GameCatalog.isTobiraAlias(lower) ->
                context.getString(R.string.game_tobira_title)
            GameCatalog.isBuroburoAlias(lower) ->
                context.getString(R.string.game_buroburo_title)
            GameCatalog.isKudakeroAlias(lower) ->
                context.getString(R.string.game_kudakero_title)
            GameCatalog.isLittleVampireAlias(lower) ->
                context.getString(R.string.game_littlevampire_title)
            GameCatalog.isIntruderAlias(lower) ->
                context.getString(R.string.game_intruder_title)
            GameCatalog.isCrescentAlias(lower) ->
                context.getString(R.string.game_crescent_title)
            GameCatalog.isTenguAlias(lower) ->
                context.getString(R.string.game_tengu_title)
            GameCatalog.isNiseNaguriAlias(lower) ->
                context.getString(R.string.game_nisenaguri_title)
            GameCatalog.isCarolAlias(lower) ->
                context.getString(R.string.game_carol_title)
            GameCatalog.isOthellotAlias(lower) ->
                context.getString(R.string.game_othellot_title)
            GameCatalog.isMasqueradeAlias(lower) ->
                context.getString(R.string.game_masquerade_title)
            GameCatalog.isDekirukanaAlias(lower) ->
                context.getString(R.string.game_dekirukana_title)
            GameCatalog.isTatakikoroshiAlias(lower) ->
                context.getString(R.string.game_tatakikoroshi_title)
            GameCatalog.isBalloonPopAlias(lower) ->
                context.getString(R.string.game_balloonpop_title)
            GameCatalog.isHiyoko2Alias(lower) ->
                context.getString(R.string.game_hiyoko2_title)
            GameCatalog.isSelfGameAlias(lower) ->
                context.getString(R.string.game_selfgame_title)
            GameCatalog.isMomoiroGuardianAlias(lower) ->
                context.getString(R.string.game_momoiroguardian_title)
            GameCatalog.isRance1ClassicAlias(lower) ->
                context.getString(R.string.game_rance1classic_title)
            GameCatalog.isRance2ClassicAlias(lower) ->
                context.getString(R.string.game_rance2classic_title)
            GameCatalog.isRance3ClassicAlias(lower) ->
                context.getString(R.string.game_rance3classic_title)
            GameCatalog.isDpsSgFahrenAlias(lower) ->
                context.getString(R.string.game_dpssgfahren_title)
            GameCatalog.isDpsSgKateiAlias(lower) ->
                context.getString(R.string.game_dpssgkatei_title)
            GameCatalog.isDpsSgNobunagaAlias(lower) ->
                context.getString(R.string.game_dpssgnobunaga_title)
            GameCatalog.isDpsSg2AntiqueAlias(lower) ->
                context.getString(R.string.game_dpssg2antique_title)
            GameCatalog.isDpsSg2IkenaiAlias(lower) ->
                context.getString(R.string.game_dpssg2ikenai_title)
            GameCatalog.isDpsSg2AkaiAlias(lower) ->
                context.getString(R.string.game_dpssg2akai_title)
            GameCatalog.isDpsSg3RabbitAlias(lower) ->
                context.getString(R.string.game_dpssg3rabbit_title)
            GameCatalog.isDpsSg3ShinkonAlias(lower) ->
                context.getString(R.string.game_dpssg3shinkon_title)
            GameCatalog.isDpsSg3SotsugyouAlias(lower) ->
                context.getString(R.string.game_dpssg3sotsugyou_title)
            GameCatalog.isFukeiAlias(lower) ->
                context.getString(R.string.game_fukei_title)
            GameCatalog.isBunkasaiAlias(lower) ->
                context.getString(R.string.game_bunkasai_title)
            GameCatalog.isNingyoAlias(lower) ->
                context.getString(R.string.game_ningyo_title)
            lower.contains("escalayer") || lower.contains("エスカレイヤー") ||
                lower.contains("超昂天使") || lower.contains("艾斯卡蕾雅") ->
                context.getString(R.string.game_escalayer_title)
            lower.contains("evenicle") || lower.contains("イブニクル") || lower.contains("夏娃") ->
                context.getString(R.string.game_evenicle_title)
            GameCatalog.isDaiakujiAlias(lower) ->
                context.getString(R.string.game_daiakuji_title)
            else -> null
        }
    }

    private fun sanitizeChromeText(raw: String): String {
        return raw
            .replace('(', ' ')
            .replace(')', ' ')
            .replace('（', ' ')
            .replace('）', ' ')
            .replace(whitespaceRegex, " ")
            .trim()
    }

    private fun formatHumanTime(ms: Long): String =
        SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(Date(ms))

    private fun formatFileTime(ms: Long): String =
        SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date(ms))
}
