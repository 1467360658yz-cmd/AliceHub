package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.widget.ProgressBar
import android.widget.TextView
import android.widget.Toast
import java.text.NumberFormat
import java.util.concurrent.atomic.AtomicReference

internal object SharedStorageMigration {
    private class Session(val manual: Boolean) {
        val latest = AtomicReference<AppStorage.MigrationProgress?>()
        @Volatile
        var displayed: AppStorage.MigrationProgress? = null
        val dialogs = mutableMapOf<Activity, ProgressDialog>()
    }

    private class ProgressDialog(activity: Activity, manual: Boolean, val onComplete: () -> Unit) {
        private val content = activity.layoutInflater.inflate(R.layout.storage_migration_progress, null)
        private val progress = content.findViewById<ProgressBar>(R.id.migration_progress)
        private val item = content.findViewById<TextView>(R.id.migration_item)
        private val percent = content.findViewById<TextView>(R.id.migration_percent)
        private val format = NumberFormat.getPercentInstance(activity.resources.configuration.locales[0])
        val dialog = AlertDialog.Builder(activity)
            .setTitle(if (manual) R.string.manual_storage_title else R.string.public_storage_migrating)
            .setView(UiKit.dialogContent(activity, content))
            .setCancelable(false)
            .show()
            .also { HighRefreshRate.apply(it) }

        fun update(status: AppStorage.MigrationProgress?) {
            val value = status?.percent ?: 0
            progress.progress = value
            percent.text = format.format(value / 100.0)
            if (status != null) item.text = status.itemName
        }
    }

    private val handler = Handler(Looper.getMainLooper())
    @Volatile
    private var running: Session? = null
    private var pendingManualResult: AppStorage.ManualResult? = null

    fun attach(activity: Activity, onComplete: () -> Unit): Boolean {
        val session = running ?: return false
        if (activity.isFinishing || activity.isDestroyed) return false
        val dialog = session.dialogs[activity] ?: try {
            ProgressDialog(activity, session.manual, onComplete).also { session.dialogs[activity] = it }
        } catch (e: Throwable) {
            Log.w("SharedStorageMigration", "Could not show migration progress dialog", e)
            return true
        }
        dialog.update(session.displayed)
        return true
    }

    fun detach(activity: Activity) {
        val binding = running?.dialogs?.remove(activity) ?: return
        val dlg = binding.dialog
        if (!activity.isDestroyed && dlg.isShowing) {
            try {
                dlg.dismiss()
            } catch (_: Throwable) {
            }
        }
    }

    fun showPendingFailureNotice(activity: Activity) {
        pendingManualResult?.let { pending ->
            if (showManualResultDialog(activity, pending)) {
                pendingManualResult = null
            }
        }
        if (AppStorage.hasPendingPublicStorageFailureNotice(activity)) showFailureNotice(activity)
    }

    private fun showManualResultDialog(host: Activity, manualResult: AppStorage.ManualResult): Boolean {
        if (host.isFinishing || host.isDestroyed) return false
        return try {
            val message = host.getString(manualResult.message, manualResult.detail)
            AlertDialog.Builder(host)
                .setTitle(R.string.manual_storage_title)
                .setMessage(message)
                .setPositiveButton(R.string.ok, null)
                .show().also {
                    (host as? ThemedActivity)?.trackHostedDialog(it)
                    HighRefreshRate.apply(it)
                }
            true
        } catch (e: Throwable) {
            Log.w("SharedStorageMigration", "Could not show manual migration result dialog", e)
            false
        }
    }

    private fun showFailureNotice(activity: Activity) {
        if (!activity.isFinishing && !activity.isDestroyed && AppStorage.consumePublicStorageFailureNotice(activity)) {
            Toast.makeText(activity, R.string.public_storage_migration_incomplete, Toast.LENGTH_LONG).show()
        }
    }

    fun start(
        activity: Activity, retry: Boolean, manualToPublic: Boolean? = null,
        onFinished: () -> Unit, onComplete: () -> Unit
    ) {
        if (UncensoredPatchManager.isAnyDownloading()) return
        if (attach(activity, onComplete)) return
        val session = Session(manualToPublic != null)
        if (session.manual) pendingManualResult = null
        running = session
        attach(activity, onComplete)
        val context = activity.applicationContext
        Thread({
            var result: AppStorage.ManualResult? = null
            val complete = try {
                val update: (AppStorage.MigrationProgress) -> Unit = { status ->
                    if (session.latest.getAndSet(status) == null) handler.post {
                        session.latest.getAndSet(null)?.let { current ->
                            session.displayed = current
                            val snapshot = session.dialogs.entries.toList()
                            for ((host, binding) in snapshot) {
                                if (!host.isFinishing && !host.isDestroyed) {
                                    binding.update(current)
                                }
                            }
                        }
                    }
                }
                if (manualToPublic != null) {
                    result = AppStorage.migrateManually(context, manualToPublic, update)
                    result.message == R.string.manual_storage_done
                } else {
                    AppStorage.preparePublicStorage(context, retry, update)
                }
            } catch (e: Exception) {
                Log.w("SharedStorageMigration", "Could not prepare shared storage", e)
                false
            }
            ErrorReportKit.markExistingCrashesSeen(context)
            handler.post {
                running = null
                val manualOutcome = if (session.manual) {
                    result ?: AppStorage.ManualResult(R.string.manual_storage_failed)
                } else null
                onFinished()
                var resultShown = false
                val snapshot = session.dialogs.entries.toList()
                session.dialogs.clear()
                for ((host, binding) in snapshot) {
                    if (!host.isFinishing && !host.isDestroyed && binding.dialog.isShowing) {
                        try {
                            binding.dialog.dismiss()
                        } catch (_: Throwable) {
                        }
                    }
                    if (host.isFinishing || host.isDestroyed) continue
                    if (!resultShown) {
                        if (manualOutcome != null) {
                            resultShown = showManualResultDialog(host, manualOutcome)
                        } else if (complete) {
                            Toast.makeText(host, R.string.public_storage_migration_done, Toast.LENGTH_LONG).show()
                            resultShown = true
                        } else {
                            showFailureNotice(host)
                            resultShown = true
                        }
                    }
                    binding.onComplete()
                }
                if (manualOutcome != null && !resultShown) {
                    pendingManualResult = manualOutcome
                }
            }
        }, "AliceHub storage migration").start()
    }
}
