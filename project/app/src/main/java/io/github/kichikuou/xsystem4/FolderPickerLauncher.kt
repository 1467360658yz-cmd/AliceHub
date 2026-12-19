package io.github.kichikuou.xsystem4

import android.app.Activity
import android.content.ActivityNotFoundException
import android.content.Intent

/**
 * Launches the folder picker used for the custom public storage directory.
 *
 * The implicit ACTION_OPEN_DOCUMENT_TREE intent lets Android resolve the OEM file
 * picker first (matching the file-picker behavior). If no handler can be opened,
 * explicitly try the AOSP DocumentsUI packages as the platform fallback.
 */
internal object FolderPickerLauncher {
    private val nativeDocumentsPackages = listOf(
        "com.android.documentsui",
        "com.google.android.documentsui"
    )

    @JvmOverloads
    fun launch(
        activity: Activity,
        requestCode: Int,
        allowWrite: Boolean = false,
        persistable: Boolean = true
    ): Boolean {
        val baseIntent = Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).apply {
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            if (allowWrite) {
                addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
            }
            if (persistable) {
                addFlags(Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION)
                addFlags(Intent.FLAG_GRANT_PREFIX_URI_PERMISSION)
            }
        }
        try {
            activity.startActivityForResult(baseIntent, requestCode)
            return true
        } catch (_: ActivityNotFoundException) {
            // Try the platform DocumentsUI below.
        } catch (_: SecurityException) {
            // Some OEM ROMs / work profiles reject implicit ACTION_OPEN_DOCUMENT_TREE.
        }
        for (packageName in nativeDocumentsPackages) {
            try {
                activity.startActivityForResult(Intent(baseIntent).setPackage(packageName), requestCode)
                return true
            } catch (_: ActivityNotFoundException) {
                // Try the next native package.
            } catch (_: SecurityException) {
                // Try the next native package.
            }
        }
        return false
    }

    fun showUnavailable(activity: Activity) {
        val message = GamepadBridge.tr(
            activity,
            "未找到可用的文件夹选择器",
            "フォルダピッカーが見つかりません",
            "No folder picker available"
        )
        android.widget.Toast.makeText(activity, message, android.widget.Toast.LENGTH_SHORT).show()
    }
}
