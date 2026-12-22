package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.app.Application
import android.app.Dialog
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInfo
import android.content.pm.PackageManager
import android.content.pm.Signature
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.text.method.LinkMovementMethod
import android.util.Log
import android.util.TypedValue
import android.view.Gravity
import android.view.ViewGroup
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.Locale
import java.util.concurrent.atomic.AtomicBoolean

object AppUpdater {
    private const val TAG = "AppUpdater"
    private const val CONNECT_TIMEOUT_MS = 15_000
    private const val READ_TIMEOUT_MS = 30_000
    private const val MAX_REDIRECTS = 6
    private val SHA256_HEX_REGEX = Regex("^[0-9a-fA-F]{64}$")
    private val ALLOWED_UPDATE_EXACT_HOSTS = setOf(
        "github.com",
        "api.github.com",
        "store.000.moe"
    )
    private val ALLOWED_UPDATE_SUFFIX_HOSTS = listOf(
        ".github.com",
        ".githubusercontent.com",
        ".000.moe",
        ".r2.cloudflarestorage.com"
    )

    @Volatile
    private var cachedRelease: UpdateCheck.ReleaseInfo? = null

    @Volatile
    private var pendingInstallApk: File? = null

    @Volatile
    private var pendingInstallNeedsPrompt: Boolean = false

    private val downloadActive = AtomicBoolean(false)

    fun isDownloadActive(): Boolean = downloadActive.get()

    fun getAvailableRelease(): UpdateCheck.ReleaseInfo? = cachedRelease

    fun setAvailableRelease(release: UpdateCheck.ReleaseInfo?) {
        cachedRelease = release
    }

    fun clearPendingForTest() {
        pendingInstallApk = null
        pendingInstallNeedsPrompt = false
        cachedRelease = null
        downloadActive.set(false)
    }

    fun checkManually(
        activity: Activity,
        onUpdateFound: ((UpdateCheck.ReleaseInfo) -> Unit)? = null
    ) {
        if (activity.isFinishing || activity.isDestroyed) return
        val cancelled = AtomicBoolean(false)
        val checkingDlg = buildIndeterminateDialog(
            activity = activity,
            message = activity.getString(R.string.update_checking_message),
            onCancel = { cancelled.set(true) }
        )
        checkingDlg.show()
        CustomPalette.applyToDialog(checkingDlg)
        (activity as? ThemedActivity)?.trackHostedDialog(checkingDlg)

        val appCtx = activity.applicationContext
        val application = appCtx as? Application
        val mainHandler = android.os.Handler(android.os.Looper.getMainLooper())
        val lifecycleUnregistered = AtomicBoolean(false)
        var lifecycleCallbacks: Application.ActivityLifecycleCallbacks? = null
        fun unregisterLifecycleCallbacks() {
            val cb = lifecycleCallbacks ?: return
            if (lifecycleUnregistered.compareAndSet(false, true)) {
                application?.unregisterActivityLifecycleCallbacks(cb)
            }
        }
        if (application != null) {
            val cb = object : Application.ActivityLifecycleCallbacks {
                override fun onActivityCreated(a: Activity, savedInstanceState: Bundle?) {}
                override fun onActivityStarted(a: Activity) {}
                override fun onActivityResumed(a: Activity) {}
                override fun onActivityPaused(a: Activity) {}
                override fun onActivityStopped(a: Activity) {}
                override fun onActivitySaveInstanceState(a: Activity, outState: Bundle) {}
                override fun onActivityDestroyed(a: Activity) {
                    if (a === activity) {
                        cancelled.set(true)
                        if (checkingDlg.isShowing) {
                            try {
                                checkingDlg.dismiss()
                            } catch (_: Throwable) {
                            }
                        }
                        unregisterLifecycleCallbacks()
                    }
                }
            }
            lifecycleCallbacks = cb
            application.registerActivityLifecycleCallbacks(cb)
        }

        val lang = AppSettings.resolveLocale(activity).language
        Thread({
            val result = UpdateCheck.checkForUpdate(
                currentCommit = BuildConfig.GIT_COMMIT,
                currentVersionCode = BuildConfig.VERSION_CODE,
                lang = lang
            )
            mainHandler.post {
                unregisterLifecycleCallbacks()
                if (checkingDlg.isShowing) {
                    try {
                        checkingDlg.dismiss()
                    } catch (_: Throwable) {
                    }
                }
                if (cancelled.get() || activity.isFinishing || activity.isDestroyed) return@post
                when (result) {
                    is UpdateCheck.CheckResult.UpdateAvailable -> {
                        cachedRelease = result.release
                        onUpdateFound?.invoke(result.release)
                        showUpdateDialog(activity, result.release)
                    }
                    is UpdateCheck.CheckResult.UpToDate -> {
                        cachedRelease = null
                        Toast.makeText(
                            appCtx,
                            activity.getString(R.string.update_already_latest, BuildConfig.VERSION_NAME),
                            Toast.LENGTH_SHORT
                        ).show()
                    }
                    is UpdateCheck.CheckResult.Failed -> {
                        showCheckFailedDialog(activity, onUpdateFound)
                    }
                }
            }
        }, "AliceHub manual update check").apply { isDaemon = true }.start()
    }

    private fun showCheckFailedDialog(
        activity: Activity,
        onUpdateFound: ((UpdateCheck.ReleaseInfo) -> Unit)?
    ) {
        if (activity.isFinishing || activity.isDestroyed) return
        val dlg = AlertDialog.Builder(activity)
            .setTitle(R.string.update_check_failed_title)
            .setMessage(R.string.update_check_failed_message)
            .setPositiveButton(R.string.update_action_retry) { _, _ ->
                checkManually(activity, onUpdateFound)
            }
            .setNeutralButton(R.string.update_action_release_page) { _, _ ->
                openUrl(activity, "https://github.com/TomorrowX6/AliceHub/releases/latest")
            }
            .setNegativeButton(R.string.cancel, null)
            .show()
        CustomPalette.applyToDialog(dlg)
        (activity as? ThemedActivity)?.trackHostedDialog(dlg)
    }

    fun showUpdateDialog(activity: Activity, release: UpdateCheck.ReleaseInfo): AlertDialog? {
        if (activity.isFinishing || activity.isDestroyed) return null
        val density = activity.resources.displayMetrics.density
        fun dp(v: Int): Int = (v * density + 0.5f).toInt()

        val container = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(24), dp(8), dp(24), dp(4))
        }

        val versionSummary = buildString {
            append(activity.getString(R.string.update_dialog_version_line, BuildConfig.VERSION_NAME, release.tag))
            if (release.apkSize > 0L) {
                append(" · ")
                append(formatSize(release.apkSize))
            }
        }
        val versionTv = TextView(activity).apply {
            text = versionSummary
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
            setTextColor(UiKit.primaryColor(activity))
            setPadding(0, 0, 0, dp(10))
        }
        container.addView(versionTv)

        val notesScroll = ScrollView(activity).apply {
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
            addView(
                TextView(activity).apply {
                    id = R.id.update_release_notes
                    text = ReleaseNotesMarkdown.render(activity, release.notes)
                    setLinkTextColor(UiKit.primaryColor(activity))
                    movementMethod = LinkMovementMethod.getInstance()
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
                    setTextColor(activity.getColor(R.color.ui_text_secondary))
                    setLineSpacing(dp(2).toFloat(), 1f)
                }
            )
        }
        container.addView(notesScroll)

        val builder = AlertDialog.Builder(activity)
            .setTitle(activity.getString(R.string.update_dialog_title, release.tag))
            .setView(container)
            .setNeutralButton(R.string.update_action_release_page) { _, _ ->
                openUrl(activity, release.releaseUrl)
            }
            .setNegativeButton(R.string.update_action_later, null)

        if (release.downloadUrls.isNotEmpty()) {
            builder.setPositiveButton(R.string.update_action_now) { _, _ ->
                startDownloadAndInstall(activity, release)
            }
        } else {
            builder.setPositiveButton(R.string.update_action_release_page) { _, _ ->
                openUrl(activity, release.releaseUrl)
            }
        }

        val dlg = builder.show()
        CustomPalette.applyToDialog(dlg)
        (activity as? ThemedActivity)?.trackHostedDialog(dlg)
        return dlg
    }

    fun startDownloadAndInstall(activity: Activity, release: UpdateCheck.ReleaseInfo) {
        if (activity.isFinishing || activity.isDestroyed) return
        if (release.downloadUrls.isEmpty()) {
            openUrl(activity, release.releaseUrl)
            return
        }
        if (!downloadActive.compareAndSet(false, true)) {
            Toast.makeText(activity, R.string.update_download_in_progress, Toast.LENGTH_SHORT).show()
            return
        }

        val dir = UpdateApkProvider.updatesDir(activity)
        val safeName = sanitizeApkFileName(release.apkName, release.tag)
        val targetApk = File(dir, safeName)

        val cancelled = AtomicBoolean(false)
        val density = activity.resources.displayMetrics.density
        fun dp(v: Int): Int = (v * density + 0.5f).toInt()

        val statusTv = TextView(activity).apply {
            text = activity.getString(R.string.update_downloading_preparing)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            setTextColor(activity.getColor(R.color.ui_text_primary))
        }
        val progressBar = ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal).apply {
            isIndeterminate = true
            max = 1000
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(12)
                bottomMargin = dp(8)
            }
        }
        val detailTv = TextView(activity).apply {
            text = if (release.apkSize > 0L) {
                "0.0 MB / ${formatSize(release.apkSize)}"
            } else {
                ""
            }
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            setTextColor(activity.getColor(R.color.ui_text_secondary))
        }
        val content = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(24), dp(14), dp(24), dp(8))
            addView(statusTv)
            addView(progressBar)
            addView(detailTv)
        }

        val progressDlg = AlertDialog.Builder(activity)
            .setTitle(activity.getString(R.string.update_downloading_title, release.tag))
            .setView(content)
            .setCancelable(false)
            .setNegativeButton(R.string.cancel) { _, _ ->
                cancelled.set(true)
            }
            .show()
        CustomPalette.applyToDialog(progressDlg)

        val appCtx = activity.applicationContext
        val application = appCtx as? Application
        val mainHandler = android.os.Handler(android.os.Looper.getMainLooper())
        val lifecycleUnregistered = AtomicBoolean(false)
        var lifecycleCallbacks: Application.ActivityLifecycleCallbacks? = null
        var resumedActivityRef: java.lang.ref.WeakReference<Activity>? =
            if (activity is LauncherActivity || activity is SettingsActivity) java.lang.ref.WeakReference(activity) else null
        fun unregisterLifecycleCallbacks() {
            val cb = lifecycleCallbacks ?: return
            if (lifecycleUnregistered.compareAndSet(false, true)) {
                application?.unregisterActivityLifecycleCallbacks(cb)
            }
        }
        if (application != null) {
            val cb = object : Application.ActivityLifecycleCallbacks {
                override fun onActivityCreated(a: Activity, savedInstanceState: Bundle?) {}
                override fun onActivityStarted(a: Activity) {}
                override fun onActivityResumed(a: Activity) {
                    if (a is LauncherActivity || a is SettingsActivity) {
                        resumedActivityRef = java.lang.ref.WeakReference(a)
                    }
                }
                override fun onActivityPaused(a: Activity) {
                    if (resumedActivityRef?.get() === a) {
                        resumedActivityRef = null
                    }
                }
                override fun onActivityStopped(a: Activity) {}
                override fun onActivitySaveInstanceState(a: Activity, outState: Bundle) {}
                override fun onActivityDestroyed(a: Activity) {
                    if (resumedActivityRef?.get() === a) {
                        resumedActivityRef = null
                    }
                    if (a === activity) {
                        if (progressDlg.isShowing) {
                            try {
                                progressDlg.dismiss()
                            } catch (_: Throwable) {
                            }
                        }
                    }
                }
            }
            lifecycleCallbacks = cb
            application.registerActivityLifecycleCallbacks(cb)
        }

        Thread({
            var errorMessage: String? = null
            var succeeded = false
            try {
                var expectedSha256 = release.sha256?.trim()?.takeIf { SHA256_HEX_REGEX.matches(it) }
                if (expectedSha256 == null && !cancelled.get()) {
                    expectedSha256 = UpdateCheck.fetchSha256ForAsset(release.tag, release.apkName)
                }
                if (expectedSha256 == null && !cancelled.get()) {
                    throw IOException("Missing SHA-256 digest for release ${release.tag}")
                }

                if (expectedSha256 != null && !cancelled.get()) {
                    succeeded = prepareUpdateApk(
                        release, targetApk, expectedSha256, cancelled,
                        onVerifying = {
                            activity.runOnUiThread {
                                if (progressDlg.isShowing && !activity.isFinishing && !activity.isDestroyed) {
                                    progressBar.isIndeterminate = true
                                    statusTv.text = activity.getString(R.string.update_verifying_package)
                                }
                            }
                        },
                        verifyPackage = { verifyApkPackage(appCtx, it) }
                    ) { url, file ->
                        val progressText = if (url == release.downloadUrls.first()) {
                            R.string.update_downloading_percent
                        } else {
                            R.string.update_downloading_fallback_percent
                        }
                        downloadWithRedirects(url, file, release.apkSize, cancelled) { downloaded, total ->
                            activity.runOnUiThread {
                                if (!progressDlg.isShowing || activity.isFinishing || activity.isDestroyed) return@runOnUiThread
                                if (total > 0L) {
                                    val permille = ((downloaded * 1000L) / total).toInt().coerceIn(0, 1000)
                                    progressBar.isIndeterminate = false
                                    progressBar.progress = permille
                                    statusTv.text = activity.getString(progressText, permille / 10)
                                    detailTv.text = "${formatSize(downloaded)} / ${formatSize(total)}"
                                } else {
                                    progressBar.isIndeterminate = true
                                    statusTv.text = activity.getString(R.string.update_downloading_preparing)
                                    detailTv.text = formatSize(downloaded)
                                }
                            }
                        }.sha256Hex
                    }
                }
            } catch (e: Exception) {
                Log.w(TAG, "Update failed", e)
                errorMessage = if (e is UpdateFileException) appCtx.getString(e.reason) else e.message
            } finally {
                downloadActive.set(false)
            }

            mainHandler.post {
                unregisterLifecycleCallbacks()
                if (progressDlg.isShowing) {
                    try {
                        progressDlg.dismiss()
                    } catch (_: Throwable) {
                    }
                }
                val deliveryActivity = if (!activity.isFinishing && !activity.isDestroyed) {
                    activity
                } else {
                    resumedActivityRef?.get()?.takeIf { !it.isFinishing && !it.isDestroyed }
                }
                if (deliveryActivity == null) {
                    if (succeeded && !cancelled.get()) {
                        pendingInstallApk = targetApk
                        pendingInstallNeedsPrompt = true
                    }
                    return@post
                }
                when {
                    cancelled.get() -> {
                        Toast.makeText(appCtx, R.string.install_cancelled_toast, Toast.LENGTH_SHORT).show()
                    }
                    succeeded -> {
                        installApk(deliveryActivity, targetApk)
                    }
                    else -> {
                        val dlg = AlertDialog.Builder(deliveryActivity)
                            .setTitle(R.string.update_download_failed_title)
                            .setMessage(
                                if (!errorMessage.isNullOrBlank()) {
                                    deliveryActivity.getString(R.string.update_download_failed_detail, errorMessage)
                                } else {
                                    deliveryActivity.getString(R.string.update_download_failed_message)
                                }
                            )
                            .setPositiveButton(R.string.update_action_retry) { _, _ ->
                                startDownloadAndInstall(deliveryActivity, release)
                            }
                            .setNeutralButton(R.string.update_action_release_page) { _, _ ->
                                openUrl(deliveryActivity, release.releaseUrl)
                            }
                            .setNegativeButton(R.string.cancel, null)
                            .show()
                        CustomPalette.applyToDialog(dlg)
                        (deliveryActivity as? ThemedActivity)?.trackHostedDialog(dlg)
                    }
                }
            }
        }, "AliceHub APK updater").apply { isDaemon = true }.start()
    }

    fun installApk(activity: Activity, apkFile: File): Boolean {
        if (activity.isFinishing || activity.isDestroyed || !apkFile.isFile) return false
        pendingInstallNeedsPrompt = false
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && !activity.packageManager.canRequestPackageInstalls()) {
            pendingInstallApk = apkFile
            val dlg = AlertDialog.Builder(activity)
                .setTitle(R.string.update_install_permission_title)
                .setMessage(R.string.update_install_permission_message)
                .setPositiveButton(R.string.update_install_permission_grant) { _, _ ->
                    try {
                        val intent = Intent(
                            Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                            Uri.parse("package:${activity.packageName}")
                        )
                        activity.startActivity(intent)
                    } catch (_: ActivityNotFoundException) {
                        Toast.makeText(activity, R.string.update_install_launch_failed, Toast.LENGTH_LONG).show()
                    }
                }
                .setNegativeButton(R.string.cancel) { _, _ ->
                    pendingInstallApk = null
                    pendingInstallNeedsPrompt = false
                }
                .show()
            CustomPalette.applyToDialog(dlg)
            (activity as? ThemedActivity)?.trackHostedDialog(dlg)
            return false
        }

        pendingInstallApk = null
        val uri = UpdateApkProvider.uriFor(activity, apkFile)
        val intent = Intent(Intent.ACTION_VIEW).apply {
            setDataAndType(uri, UpdateApkProvider.APK_MIME_TYPE)
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        return try {
            activity.startActivity(intent)
            true
        } catch (e: ActivityNotFoundException) {
            Log.w(TAG, "Failed to launch APK installer", e)
            Toast.makeText(activity, R.string.update_install_launch_failed, Toast.LENGTH_LONG).show()
            false
        }
    }

    fun resumePendingInstall(activity: Activity): Boolean {
        val pending = pendingInstallApk ?: return false
        if (activity.isFinishing || activity.isDestroyed) return false
        if (!pending.isFile) {
            pendingInstallApk = null
            pendingInstallNeedsPrompt = false
            return false
        }
        if (pendingInstallNeedsPrompt) {
            pendingInstallNeedsPrompt = false
            return installApk(activity, pending)
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && !activity.packageManager.canRequestPackageInstalls()) {
            return false
        }
        return installApk(activity, pending)
    }

    @JvmStatic
    fun sanitizeApkFileName(rawName: String, tag: String): String {
        val base = rawName.substringAfterLast('/').substringAfterLast('\\').trim()
        val safe = base.replace(Regex("""[^A-Za-z0-9._\-]"""), "_")
        if (safe.isNotEmpty() && !safe.contains("..") && safe.endsWith(".apk", ignoreCase = true)) {
            return safe
        }
        val cleanTag = tag.replace(Regex("""[^A-Za-z0-9._\-]"""), "_").ifEmpty { "latest" }
        return "AliceHub-$cleanTag.apk"
    }

    @JvmStatic
    fun verifyApkIntegrity(
        file: File,
        expectedSize: Long,
        expectedSha256: String?,
        precomputedSha256: String? = null
    ): Boolean {
        if (!file.isFile || file.length() < 4L) return false
        if (expectedSize > 0L && file.length() != expectedSize) return false
        val expected = expectedSha256?.trim().orEmpty()
        if (!SHA256_HEX_REGEX.matches(expected)) return false
        // Verify ZIP/APK local file header magic ("PK\x03\x04").
        val magic = ByteArray(4)
        FileInputStream(file).use { fis ->
            if (fis.read(magic) != 4) return false
        }
        if (magic[0] != 0x50.toByte() || magic[1] != 0x4B.toByte() ||
            magic[2] != 0x03.toByte() || magic[3] != 0x04.toByte()
        ) {
            return false
        }
        val actual = precomputedSha256 ?: computeSha256(file)
        if (!actual.equals(expected, ignoreCase = true)) return false
        return true
    }

    private fun sha256Hex(bytes: ByteArray): String {
        val digest = MessageDigest.getInstance("SHA-256").digest(bytes)
        return digest.joinToString("") { "%02x".format(Locale.ROOT, it) }
    }

    @JvmStatic
    @Suppress("DEPRECATION")
    internal fun extractSigningCertSha256Set(info: PackageInfo): Set<String> {
        val rawSigs: Array<Signature>? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            val si = info.signingInfo
            if (si != null) {
                if (si.hasMultipleSigners()) {
                    si.apkContentsSigners
                } else {
                    si.apkContentsSigners?.takeIf { it.isNotEmpty() } ?: si.signingCertificateHistory
                }
            } else {
                info.signatures
            }
        } else {
            info.signatures
        }
        if (rawSigs.isNullOrEmpty()) return emptySet()
        val out = LinkedHashSet<String>(rawSigs.size)
        for (sig in rawSigs) {
            val bytes = sig.toByteArray()
            if (bytes.isEmpty()) continue
            out.add(sha256Hex(bytes))
        }
        return out
    }

    @JvmStatic
    @Suppress("DEPRECATION")
    fun verifyApkPackage(context: Context, file: File): Boolean {
        return try {
            val pm = context.packageManager
            val installedInfo: PackageInfo?
            val archiveInfo: PackageInfo?
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                val flags = PackageManager.PackageInfoFlags.of(PackageManager.GET_SIGNING_CERTIFICATES.toLong())
                installedInfo = pm.getPackageInfo(context.packageName, flags)
                archiveInfo = pm.getPackageArchiveInfo(file.absolutePath, flags)
            } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                val flags = PackageManager.GET_SIGNING_CERTIFICATES
                installedInfo = pm.getPackageInfo(context.packageName, flags)
                archiveInfo = pm.getPackageArchiveInfo(file.absolutePath, flags)
            } else {
                val flags = PackageManager.GET_SIGNATURES
                installedInfo = pm.getPackageInfo(context.packageName, flags)
                archiveInfo = pm.getPackageArchiveInfo(file.absolutePath, flags)
            }
            if (installedInfo == null || archiveInfo == null) return false
            if (archiveInfo.packageName != context.packageName) return false
            val installedCerts = extractSigningCertSha256Set(installedInfo)
            val archiveCerts = extractSigningCertSha256Set(archiveInfo)
            installedCerts.isNotEmpty() && installedCerts == archiveCerts
        } catch (_: Throwable) {
            false
        }
    }

    private fun normalizeHost(rawHost: String?): String =
        rawHost?.trim()?.trimEnd('.')?.lowercase(Locale.ROOT).orEmpty()

    private fun isOfficialUpdateHost(host: String): Boolean {
        if (host.isEmpty()) return false
        if (host in ALLOWED_UPDATE_EXACT_HOSTS) return true
        return ALLOWED_UPDATE_SUFFIX_HOSTS.any { suffix ->
            host.length > suffix.length && host.endsWith(suffix)
        }
    }

    @JvmStatic
    @JvmOverloads
    fun isAllowedUpdateUrl(url: URL, initialHost: String? = null): Boolean {
        if (!url.protocol.equals("https", ignoreCase = true)) return false
        if (!url.userInfo.isNullOrEmpty()) return false
        val host = normalizeHost(url.host)
        if (host.isEmpty()) return false
        if (isOfficialUpdateHost(host)) return true
        val normInitial = normalizeHost(initialHost)
        return normInitial.isNotEmpty() && host == normInitial
    }

    @JvmStatic
    fun computeSha256(file: File): String {
        val digest = MessageDigest.getInstance("SHA-256")
        val buf = ByteArray(16 * 1024)
        FileInputStream(file).use { input ->
            while (true) {
                val n = input.read(buf)
                if (n <= 0) break
                digest.update(buf, 0, n)
            }
        }
        return digest.digest().joinToString("") { "%02x".format(Locale.ROOT, it) }
    }

    private class UpdateFileException(val reason: Int) : IOException()

    internal fun interface ApkDownload {
        /** Returns the SHA-256 computed while streaming the file. */
        @Throws(IOException::class)
        fun fetch(url: String, destination: File): String
    }

    @JvmStatic
    @JvmName("prepareUpdateApk")
    @Throws(IOException::class)
    internal fun prepareUpdateApk(
        release: UpdateCheck.ReleaseInfo,
        target: File,
        expectedSha256: String,
        cancelled: AtomicBoolean,
        onVerifying: () -> Unit,
        verifyPackage: (File) -> Boolean,
        download: ApkDownload
    ): Boolean {
        // Once the digest matches, another mirror can only supply the same APK.
        // A local package rejection or storage failure must end this attempt.
        fun checkPackage(file: File): Boolean {
            if (cancelled.get()) return false
            if (!verifyPackage(file)) throw UpdateFileException(R.string.update_package_rejected)
            return !cancelled.get()
        }

        if (cancelled.get()) return false
        if (target.isFile) {
            onVerifying()
            if (verifyApkIntegrity(target, release.apkSize, expectedSha256)) return checkPackage(target)
        }

        // Keep unverified bytes out of the provider's flat namespace while giving
        // PackageManager an archive with a conventional .apk extension.
        val dir = requireNotNull(target.parentFile)
        cleanStaleUpdateFiles(dir, keepName = target.name)
        val staging = File(dir, "staging")
        if (!staging.mkdirs() && !staging.isDirectory) throw UpdateFileException(R.string.update_save_failed)
        val part = File(staging, "update.apk")
        var lastError: IOException? = null
        try {
            for (url in release.downloadUrls) {
                if (cancelled.get()) return false
                if (part.exists() && !part.delete()) throw UpdateFileException(R.string.update_save_failed)
                val sha = try {
                    download.fetch(url, part)
                } catch (e: IOException) {
                    lastError = e
                    continue
                }
                if (cancelled.get()) return false
                onVerifying()
                if (!verifyApkIntegrity(part, release.apkSize, expectedSha256, precomputedSha256 = sha)) {
                    lastError = IOException("Downloaded APK failed integrity verification")
                    continue
                }
                if (!checkPackage(part)) return false
                if (!part.renameTo(target)) throw UpdateFileException(R.string.update_save_failed)
                return true
            }
            if (cancelled.get()) return false
            throw lastError ?: IOException("No update URL")
        } finally {
            part.delete()
        }
    }

    private data class DownloadResult(val bytesWritten: Long, val sha256Hex: String)

    private fun downloadWithRedirects(
        urlStr: String,
        destFile: File,
        expectedSize: Long,
        cancelled: AtomicBoolean,
        onProgress: (downloaded: Long, total: Long) -> Unit
    ): DownloadResult {
        var currentUrl = URL(urlStr)
        if (!currentUrl.protocol.equals("https", ignoreCase = true)) {
            throw IOException("Refusing non-HTTPS update URL")
        }
        if (!isAllowedUpdateUrl(currentUrl)) {
            throw IOException("Refusing untrusted update host: ${currentUrl.host}")
        }
        val initialHost = normalizeHost(currentUrl.host)
        var hops = 0
        while (hops <= MAX_REDIRECTS) {
            if (cancelled.get()) throw IOException("Cancelled")
            if (!currentUrl.protocol.equals("https", ignoreCase = true)) {
                throw IOException("Refusing non-HTTPS update URL")
            }
            if (!isAllowedUpdateUrl(currentUrl, initialHost)) {
                throw IOException("Refusing update redirect to untrusted host: ${currentUrl.host}")
            }
            val conn = currentUrl.openConnection() as HttpURLConnection
            conn.instanceFollowRedirects = false
            conn.connectTimeout = CONNECT_TIMEOUT_MS
            conn.readTimeout = READ_TIMEOUT_MS
            conn.setRequestProperty("User-Agent", "AliceHub")
            try {
                val code = conn.responseCode
                if (code == HttpURLConnection.HTTP_MOVED_PERM ||
                    code == HttpURLConnection.HTTP_MOVED_TEMP ||
                    code == HttpURLConnection.HTTP_SEE_OTHER ||
                    code == 307 ||
                    code == 308
                ) {
                    val location = conn.getHeaderField("Location")
                        ?: throw IOException("Redirect without Location header")
                    currentUrl = URL(currentUrl, location)
                    hops++
                    continue
                }
                if (code != HttpURLConnection.HTTP_OK) {
                    throw IOException("HTTP $code")
                }

                val headerLen = conn.contentLengthLong
                val totalBytes = when {
                    headerLen > 0L -> headerLen
                    expectedSize > 0L -> expectedSize
                    else -> -1L
                }
                val digest = MessageDigest.getInstance("SHA-256")
                val buf = ByteArray(16 * 1024)
                var written = 0L
                var lastReportMs = 0L
                conn.inputStream.use { input ->
                    FileOutputStream(destFile).use { output ->
                        while (true) {
                            if (cancelled.get()) throw IOException("Cancelled")
                            val read = input.read(buf)
                            if (read <= 0) break
                            output.write(buf, 0, read)
                            digest.update(buf, 0, read)
                            written += read
                            val now = System.currentTimeMillis()
                            if (now - lastReportMs >= 100L) {
                                lastReportMs = now
                                onProgress(written, totalBytes)
                            }
                        }
                        output.flush()
                    }
                }
                onProgress(written, totalBytes)
                val sha = digest.digest().joinToString("") { "%02x".format(Locale.ROOT, it) }
                return DownloadResult(written, sha)
            } finally {
                conn.disconnect()
            }
        }
        throw IOException("Too many redirects")
    }

    private fun cleanStaleUpdateFiles(dir: File, keepName: String) {
        dir.listFiles()?.forEach { child ->
            if (child.name != keepName) {
                try {
                    child.delete()
                } catch (_: Throwable) {
                }
            }
        }
    }

    private fun formatSize(bytes: Long): String {
        if (bytes < 1024L * 1024L) {
            return String.format(Locale.ROOT, "%.0f KB", bytes / 1024.0)
        }
        return String.format(Locale.ROOT, "%.1f MB", bytes / (1024.0 * 1024.0))
    }

    private fun openUrl(activity: Activity, url: String) {
        try {
            activity.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url)))
        } catch (_: ActivityNotFoundException) {
            Toast.makeText(activity, url, Toast.LENGTH_LONG).show()
        }
    }

    private fun buildIndeterminateDialog(
        activity: Activity,
        message: String,
        onCancel: () -> Unit
    ): Dialog {
        val density = activity.resources.displayMetrics.density
        fun dp(v: Int): Int = (v * density + 0.5f).toInt()
        val row = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(24), dp(20), dp(24), dp(20))
            addView(
                ProgressBar(activity),
                LinearLayout.LayoutParams(dp(28), dp(28))
            )
            addView(
                TextView(activity).apply {
                    text = message
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
                    setTextColor(activity.getColor(R.color.ui_text_primary))
                    setPadding(dp(16), 0, 0, 0)
                },
                LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
            )
        }
        return AlertDialog.Builder(activity)
            .setView(row)
            .setCancelable(true)
            .setOnCancelListener { onCancel() }
            .create()
    }
}
