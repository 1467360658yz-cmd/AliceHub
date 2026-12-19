package io.github.kichikuou.xsystem4

import android.annotation.SuppressLint
import android.app.Activity
import android.app.ActivityManager
import android.app.AlertDialog
import android.app.Dialog
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.Process
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import android.text.InputType
import android.util.Log
import android.view.Gravity
import android.view.LayoutInflater
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.BaseAdapter
import android.widget.Button
import android.widget.EditText
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.TextView
import android.widget.Toast
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

internal const val SAVE_IMPORT_TMP_PREFIX = ".save_import_tmp"
private const val SAVE_BACKUP_KEEP = 5
private const val REQ_IMPORT_DIR = 102
private const val REQ_IMPORT_FILES = 103
private const val REQ_EXPORT_ZIP = 104
private const val REQ_EXPORT_DIR = 105
private const val REQ_EXPORT_SINGLE_FILE = 106

data class SaveTarget(
    val displayName: String,
    val dirName: String,
    val saveDir: File,
    val externalGameDir: File?
)

data class SaveFileEntry(
    val file: File,
    val relativePath: String,
    val sizeBytes: Long,
    val lastModified: Long,
    val tag: String
)

private class SaveFileAdapter(
    private val activity: Activity,
    private var entries: List<SaveFileEntry>
) : BaseAdapter() {

    private class ViewHolder(
        val title: TextView,
        val chip1: TextView?,
        val meta: TextView
    )

    var accentColor: Int? = null
    private val inflater: LayoutInflater = LayoutInflater.from(activity)
    private val dateFormat = SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.getDefault())

    fun update(newEntries: List<SaveFileEntry>) {
        entries = newEntries
        notifyDataSetChanged()
    }

    override fun getCount(): Int = entries.size
    override fun getItem(position: Int): SaveFileEntry = entries[position]
    override fun getItemId(position: Int): Long = position.toLong()

    override fun getView(position: Int, convertView: View?, parent: ViewGroup?): View {
        val view: View
        val holder: ViewHolder
        if (convertView != null && convertView.tag is ViewHolder) {
            view = convertView
            holder = view.tag as ViewHolder
        } else {
            view = inflater.inflate(R.layout.list_item_entry, parent, false)
            holder = ViewHolder(
                title = view.findViewById(R.id.title),
                chip1 = view.findViewById(R.id.chip1),
                meta = view.findViewById(R.id.meta)
            )
            view.tag = holder
        }
        val entry = entries[position]

        holder.title.text = entry.relativePath
        val tagToneValue = tagTone(entry.file.name)
        UiKit.bindChips(
            view,
            if (entry.tag.isNotEmpty()) {
                listOf(UiKit.Chip(entry.tag, tagToneValue))
            } else {
                emptyList()
            }
        )
        val customAccent = accentColor
        if (entry.tag.isNotEmpty() && tagToneValue == UiKit.Tone.PRIMARY && customAccent != null) {
            holder.chip1?.let { UiKit.styleAccentChip(it, customAccent) }
        }
        val dateStr = dateFormat.format(Date(entry.lastModified))
        holder.meta.text = "${formatFileSize(entry.sizeBytes)} · $dateStr"
        return view
    }

    /** Game-wide saves stand out from the per-slot ones; crash logs get a warning tint. */
    private fun tagTone(fileName: String): UiKit.Tone {
        val lower = ArchiveExtractor.repairSjisAsGbkMojibake(fileName).lowercase(Locale.ROOT)
        return when {
            lower in GLOBAL_SAVE_FILES ||
                lower.endsWith("_pc3.sav") || lower.endsWith("_pc3user.sav") ||
                lower.endsWith("_pc3conf.sav") || lower.endsWith("_pc3enquete.sav") ||
                lower.endsWith("_ｃｇモード.asd") || lower.endsWith("_回想モード.asd") ||
                lower.endsWith("_音楽モード.asd") || lower.endsWith("_共有.asd") ||
                lower.endsWith("_システム共通データ.asd") ||
                GameCatalog.isHarukaSystemSaveFileName(fileName) ||
                lower.endsWith(".msgskip") -> UiKit.Tone.PRIMARY
            lower.endsWith(".log") -> UiKit.Tone.WARNING
            else -> UiKit.Tone.NEUTRAL
        }
    }

    private companion object {
        val GLOBAL_SAVE_FILES = setOf(
            "globalsave.asd", "globalsavedata.asd", "collection.asd", "msgskip.asd",
            "afcgmode.asd", "afcommon.asd", "afconfig.asd", "afbgmmode.asd",
            "afinfo.asd", "afmemmode.asd",
            "esca.sav", "escauser.sav", "escaenquete.sav",
            "escalayerreboot_afcgmode.asd", "escalayerreboot_afcommon.asd",
            "escalayerreboot_afconfig.asd", "escalayerreboot_afbgmmode.asd",
            "escalayerreboot_afinfo.asd", "escalayerreboot_afmemmode.asd",
            "ixseal_afcgmode.asd", "ixseal_afcommon.asd", "ixseal_afconfig.asd",
            "ixseal_afbgmmode.asd", "ixseal_afinfo.asd", "ixseal_afmemmode.asd",
            "ixseal_extra.sav",
            "maman_afcgmode.asd", "maman_afcommon.asd", "maman_afconfig.asd",
            "maman_afbgmmode.asd", "maman_afinfo.asd", "maman_afmemmode.asd",
            "maman_extra.sav", "maman_user.sav",
            "haharanman_afcgmode.asd", "haharanman_afcommon.asd", "haharanman_afconfig.asd",
            "haharanman_afbgmmode.asd", "haharanman_afinfo.asd", "haharanman_afmemmode.asd",
            "haharanman_collection.sav", "haharanman_user.sav", "haharanman_enquete.sav",
            "pc3.sav", "pc3user.sav", "pc3conf.sav", "pc3enquete.sav",
            "nightrmemmodeinfo.asd", "nightrcommongamedata.asd",
            "nightrafcgmode.asd", "nightrafcommon.asd", "nightrafconfig.asd",
            "nightrafbgmmode.asd", "nightrafinfo.asd", "nightrafmemmode.asd",
            "tuma3extra.sav", "tuma3user.sav", "tuma3enquete.sav",
            "tsuma3so_junai_afcgmode.asd", "tsuma3so_junai_afcommon.asd",
            "tsuma3so_junai_afconfig.asd", "tsuma3so_junai_afbgmmode.asd",
            "tsuma3so_junai_afinfo.asd", "tsuma3so_junai_afmemmode.asd",
            "tsuma3so_junai_extra.sav", "tsuma3so_junai_user.sav",
            "tsuma3so_netorare_afcgmode.asd", "tsuma3so_netorare_afcommon.asd",
            "tsuma3so_netorare_afconfig.asd", "tsuma3so_netorare_afbgmmode.asd",
            "tsuma3so_netorare_afinfo.asd", "tsuma3so_netorare_afmemmode.asd",
            "tsuma3so_netorare_extra.sav", "tsuma3so_netorare_user.sav",
            "memmodeinfo.asd", "commongamedata.asd",
            "妻しぼりsys.asd", "嵢偟傏傝sys.asd", "tsumashiborisys.asd",
            "config.asd", "progress.asd", "joypad.asd",
            "keyfile.dat", "msgskip.dat", "msgskipflag.sav",
            "已读文本跳过.asd", "既読スキップ.asd",
            "共有.asd", "ｃｇモード.asd", "回想モード.asd", "音楽モード.asd", "3dsetting.asd",
            "システム共通データ.asd",
            "超昂閃忍ハルカsf.asd", "超昂閃忍ハルカsys.asd", "超昂閃忍ハルカfn.asd",
            "超昂闪忍遥sf.asd", "超昂闪忍遥sys.asd", "超昂闪忍遥fn.asd",
            "harukasf.asd", "harukasys.asd", "harukafn.asd",
            "gameenquete.asd", "commonsystemdata.sav", "volume.sav"
        )
    }
}

private fun formatFileSize(bytes: Long): String {
    return when {
        bytes < 1024L -> "${bytes} B"
        bytes < 1024L * 1024L -> String.format(Locale.US, "%.1f KB", bytes / 1024.0)
        else -> String.format(Locale.US, "%.2f MB", bytes / (1024.0 * 1024.0))
    }
}

internal fun isGameProcessRunning(context: Context): Boolean =
    GameCatalog.isGameProcessRunning(context)

internal fun ensureGameNotRunning(activity: Activity, onProceed: () -> Unit) {
    if (activity.isFinishing || activity.isDestroyed) return
    if (!GameCatalog.isGameProcessRunning(activity)) {
        onProceed()
        return
    }
    val lang = AppSettings.resolveLocale(activity).language
    val title = when {
        lang.startsWith("zh") -> "游戏正在运行"
        lang.startsWith("ja") -> "ゲームが実行中です"
        else -> "Game Is Running"
    }
    val message = when {
        lang.startsWith("zh") -> "请先结束后台游戏再执行此操作。"
        lang.startsWith("ja") -> "バックグラウンドのゲームを終了して続行しますか？"
        else -> "Close the background game and continue?"
    }
    val confirmLabel = when {
        lang.startsWith("zh") -> "结束并继续"
        lang.startsWith("ja") -> "終了して続行"
        else -> "Close & Continue"
    }
    val dlg = AlertDialog.Builder(activity)
        .setTitle(title)
        .setMessage(message)
        .setPositiveButton(confirmLabel) { _, _ ->
            GameCatalog.killRunningGameProcess(activity)
            GameCatalog.waitForGameProcessExit(
                activity = activity,
                onExited = {
                    if (!activity.isFinishing && !activity.isDestroyed) onProceed()
                },
                onTimeout = {
                    if (!activity.isFinishing && !activity.isDestroyed) {
                        GameCatalog.showGameStopFailedToast(activity)
                    }
                }
            )
        }
        .setNegativeButton(R.string.cancel, null)
        .show()
    HighRefreshRate.apply(dlg)
    (activity as? GameAccentHost)?.activeGameAccentColor()?.let { UiKit.tintAlertDialog(dlg, it) }
    (activity as? ThemedActivity)?.trackHostedDialog(dlg)
}

// Status-card views live in save_manager_header, added with addHeaderView. Lint only
// sees the activity layout, so those ids look missing.
@SuppressLint("MissingInflatedId")
open class SaveManagerActivity : ThemedActivity(), GameAccentHost {
    companion object {
        const val EXTRA_DIR_NAME = "EXTRA_DIR_NAME"
        const val EXTRA_GAME_ID = "EXTRA_GAME_ID"

        private const val STATE_TARGET_DIR = "save_mgr_target_dir"
        private const val STATE_EXPORT_AS_PC = "save_mgr_export_as_pc"
        private const val STATE_SINGLE_EXPORT_FILE = "save_mgr_single_export_file"
        private const val STATE_SINGLE_EXPORT_AS_PC = "save_mgr_single_export_as_pc"

        // Import/export/restore jobs outlive the activity instance: rotating or switching
        // dark mode must not orphan a half-done copy (or let a second one start alongside
        // it). Results go to whichever instance is current when the job ends via WeakReference.
        private val opScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
        @Volatile
        private var opJob: Job? = null
        @Volatile
        private var opProgressMessage: String? = null
        @Volatile
        private var liveHostRef: java.lang.ref.WeakReference<SaveManagerActivity>? = null

        internal fun hasActiveSaveOperation(): Boolean = opJob?.isActive == true

        private fun launchSaveOp(block: suspend CoroutineScope.() -> Unit): Job =
            opScope.launch(block = block)

        private fun onHost(action: (SaveManagerActivity) -> Unit) {
            val host = liveHostRef?.get()
            if (host != null && !host.isFinishing && !host.isDestroyed) {
                action(host)
            }
        }

        private fun hostMessage(appCtx: Context, title: String, message: String) {
            val host = liveHostRef?.get()
            if (host != null && !host.isFinishing && !host.isDestroyed) {
                host.showMessageDialog(title, message)
            } else {
                Toast.makeText(appCtx, "$title: $message", Toast.LENGTH_LONG).show()
            }
        }

        private fun gameRunningAbortMessage(context: Context): String =
            GamepadBridge.tr(
                context,
                "游戏正在运行，已取消存档写入以防损坏",
                "ゲームが実行中のため、セーブデータの書き込みを中止しました",
                "Game is running; save modification aborted to prevent corruption"
            )

        private fun ensureProcessStoppedOnIo(context: Context) {
            if (GameCatalog.isGameProcessRunning(context)) {
                throw IOException(gameRunningAbortMessage(context))
            }
        }

        private fun isBackupableSaveFile(file: File): Boolean =
            file.isFile && !file.name.startsWith(".") && !SaveBackupRestore.isDiagnosticLogFile(file.name)

        private fun hasExistingSavesInDir(dir: File): Boolean =
            dir.walkTopDown().any(::isBackupableSaveFile)

        private fun listSaveBackupsFor(context: Context, dirName: String): List<File> =
            AppStorage.backupDir(context, dirName).listFiles()
                ?.filter { it.isFile && it.name.endsWith(".zip") }
                ?.sortedByDescending { it.name }
                .orEmpty()

        /**
         * Zips every save in [saveDir] into the backup folder before an import, clear, or restore
         * overwrites them, keeping the newest [SAVE_BACKUP_KEEP]. Returns null if there was
         * nothing to back up. Runs on an IO thread without capturing an Activity reference.
         */
        internal fun backupSavesInDir(context: Context, saveDir: File, dirName: String): File? {
            val files = saveDir.walkTopDown().filter(::isBackupableSaveFile).toList()
            if (files.isEmpty()) return null
            val dir = AppStorage.backupDir(context, dirName)
            dir.mkdirs()
            val stamp = SimpleDateFormat("yyyyMMdd_HHmmss_SSS", Locale.US).format(Date())
            val out = File(dir, "SaveData_$stamp.zip")
            val tmp = File(dir, ".${out.name}.tmp")
            try {
                ZipOutputStream(tmp.outputStream().buffered()).use { zos ->
                    for (f in files) {
                        val zipEntry = ZipEntry("SaveData/" + f.relativeTo(saveDir).invariantSeparatorsPath)
                        val lastModified = f.lastModified()
                        if (lastModified > 0L) {
                            zipEntry.time = lastModified
                        }
                        zos.putNextEntry(zipEntry)
                        f.inputStream().buffered().use { it.copyTo(zos) }
                        zos.closeEntry()
                    }
                }
                if (!tmp.isFile || tmp.length() <= 0L) {
                    throw IOException("Backup archive is empty")
                }
                if (!tmp.renameTo(out)) {
                    throw IOException("Cannot write save backup")
                }
            } catch (e: Exception) {
                tmp.delete()
                throw e
            }
            listSaveBackupsFor(context, dirName).drop(SAVE_BACKUP_KEEP).forEach { it.delete() }
            return out
        }

        private fun restoreSavesFromBackupSafely(
            appCtx: Context,
            backup: File,
            saveDir: File,
            dirName: String
        ): Int {
            ensureProcessStoppedOnIo(appCtx)
            return SaveBackupRestore.restore(backup, saveDir, beforeSwap = {
                ensureProcessStoppedOnIo(appCtx)
                backupSavesInDir(appCtx, saveDir, dirName)
            })
        }

        private fun formatArchiveImportErrorForContext(context: Context, e: Throwable): String {
            val raw = e.message ?: ""
            val lang = AppSettings.resolveLocale(context).language
            if (raw.startsWith("ENCRYPTED:")) {
                return when {
                    lang.startsWith("zh") -> "不支持加密压缩包，请解压后导入"
                    lang.startsWith("ja") -> "パスワード付きアーカイブには非対応です"
                    else -> "Password-protected archives are not supported"
                }
            }
            if (raw.startsWith("ENOSPC:")) {
                return context.getString(R.string.import_no_space)
            }
            return e.localizedMessage ?: context.getString(R.string.error)
        }

        private data class DocNode(val documentId: String, val name: String, val isDirectory: Boolean)

        private fun listDocumentChildrenFor(
            context: Context,
            treeUri: Uri,
            parentDocId: String
        ): List<DocNode> {
            val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentDocId)
            val projection = arrayOf(
                DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE
            )
            val result = mutableListOf<DocNode>()
            context.contentResolver.query(childrenUri, projection, null, null, null)?.use { cursor ->
                val idIdx = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
                val nameIdx = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
                val mimeIdx = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_MIME_TYPE)
                if (idIdx < 0 || nameIdx < 0) return result
                while (cursor.moveToNext()) {
                    if (cursor.isNull(idIdx) || cursor.isNull(nameIdx)) continue
                    val id = cursor.getString(idIdx)?.takeIf { it.isNotEmpty() } ?: continue
                    val name = cursor.getString(nameIdx)?.takeIf { it.isNotEmpty() } ?: continue
                    val mime = if (mimeIdx >= 0 && !cursor.isNull(mimeIdx)) cursor.getString(mimeIdx) else null
                    val isDir = mime == DocumentsContract.Document.MIME_TYPE_DIR
                    result.add(DocNode(id, name, isDir))
                }
            }
            return result
        }

        private fun isInsideStatic(root: File, file: File): Boolean {
            val r = root.canonicalPath
            val f = file.canonicalPath
            return f.startsWith(r + File.separator)
        }

        private fun extractSaveArchiveToTargetStatic(
            context: Context,
            uri: Uri,
            targetDir: File,
            paths: SaveImportPaths,
            writes: SaveImportPaths.ImportWrites
        ): Int {
            val tempDir = File(context.filesDir, "$SAVE_IMPORT_TMP_PREFIX${System.nanoTime()}")
            tempDir.mkdirs()
            try {
                ArchiveExtractor.extractUriToDirectory(
                    context = context,
                    uri = uri,
                    destDir = tempDir,
                    tempScratchParent = context.cacheDir,
                    decodePath = paths::decodeArchivePath
                )
                ensureProcessStoppedOnIo(context)
                return paths.importExtractedArchive(tempDir, targetDir, writes)
            } finally {
                tempDir.deleteRecursively()
            }
        }

        private fun copyDocumentTreeToInternalStatic(
            context: Context,
            treeUri: Uri,
            parentDocId: String,
            destDir: File,
            paths: SaveImportPaths,
            writes: SaveImportPaths.ImportWrites,
            rootDir: File = destDir
        ): Int {
            destDir.mkdirs()
            var count = 0
            for (child in listDocumentChildrenFor(context, treeUri, parentDocId)) {
                if (child.name.startsWith(".")) continue
                val cleanName = paths.nameForImport(child.name, destDir == rootDir && !child.isDirectory) ?: continue
                if (child.isDirectory) {
                    val subDir = File(destDir, cleanName)
                    if (!isInsideStatic(rootDir, subDir)) continue
                    count += copyDocumentTreeToInternalStatic(context, treeUri, child.documentId, subDir, paths, writes, rootDir)
                } else {
                    val outFile = File(destDir, cleanName)
                    if (!isInsideStatic(rootDir, outFile)) continue
                    if (copyDocumentToInternalStatic(context, treeUri, child, outFile, writes)) {
                        count++
                    }
                }
            }
            return count
        }

        private fun copyDocumentToInternalStatic(
            context: Context,
            treeUri: Uri,
            child: DocNode,
            outFile: File,
            writes: SaveImportPaths.ImportWrites,
            fallback: Boolean = false
        ): Boolean {
            val docUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, child.documentId)
            val parentDir = outFile.parentFile
            if (parentDir != null && !parentDir.isDirectory) {
                parentDir.mkdirs()
            }
            val tmpFile = File(parentDir, ".imp_${System.nanoTime()}.tmp")
            try {
                context.contentResolver.openInputStream(docUri)?.use { input ->
                    tmpFile.outputStream().buffered().use { output -> input.copyTo(output) }
                } ?: return false
                if (fallback) writes.stageFallback(tmpFile, outFile) else writes.write(tmpFile, outFile)
                return true
            } finally {
                tmpFile.delete()
            }
        }

        private fun queryDisplayNameStatic(context: Context, uri: Uri): String? {
            context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
                val idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (idx >= 0 && cursor.moveToFirst()) {
                    return cursor.getString(idx)
                }
            }
            return uri.lastPathSegment
        }

        internal data class ExportResult(
            val exported: Int,
            val converted: Int,
            val xsystem4OnlyFiles: List<String> = emptyList()
        )

        @JvmStatic
        fun isExcludedFromPcExport(fileName: String): Boolean {
            val lower = fileName.lowercase(Locale.ROOT)
            return lower.endsWith(".bak") ||
                lower.endsWith(".log") ||
                lower.endsWith(".comment") ||
                lower.endsWith(".mod.absent")
        }

        @JvmStatic
        fun filterEntriesForExport(
            entries: List<SaveFileEntry>,
            asPc: Boolean
        ): List<SaveFileEntry> {
            if (!asPc) return entries.toList()
            return entries.filter { entry -> !isExcludedFromPcExport(entry.file.name) }
        }

        @JvmStatic
        @JvmOverloads
        fun resolveAinFile(
            gameDir: File?,
            launchTarget: File? = null,
            isDsrTarget: Boolean = false
        ): File? {
            if (gameDir == null || !gameDir.isDirectory || GameCatalog.isSystem3xGameDir(gameDir)) {
                return null
            }
            if (isDsrTarget) {
                System4BootEntry.bootConfigurations(gameDir)
                    .firstOrNull { System4BootEntry.iniUsesDaiSengokuSaveFolder(it.ini) == true }
                    ?.script
                    ?.takeIf { it.isFile }
                    ?.let { return it }
            }
            val effectiveTarget = launchTarget ?: System4BootEntry.resolveDefaultLaunchTarget(gameDir)
            val targetUsesDsr = !isDsrTarget && System4BootEntry.usesDaiSengokuSaveFolder(gameDir, effectiveTarget)
            if (!targetUsesDsr) {
                val targetLower = effectiveTarget.name.lowercase(Locale.ROOT)
                if (effectiveTarget.isFile &&
                    ((targetLower.endsWith(".ain") && targetLower != "system39.ain") ||
                        (targetLower.endsWith(".chs") && targetLower != "alicestart.chs"))
                ) {
                    return effectiveTarget
                }
                val iniFile = System4BootEntry.resolveIniForSaveFolder(gameDir, effectiveTarget)
                if (iniFile != null && iniFile.isFile && iniFile.length() <= 256L * 1024L) {
                    val raw = runCatching { iniFile.readBytes() }.getOrNull()
                    if (raw != null) {
                        for (code in System4BootEntry.extractCodeNames(raw)) {
                            val script = System4BootEntry.resolveConfiguredScript(code, gameDir)
                            if (script != null && script.isFile) return script
                        }
                    }
                }
            } else {
                System4BootEntry.bootConfigurations(gameDir)
                    .firstOrNull { System4BootEntry.iniUsesDaiSengokuSaveFolder(it.ini) != true }
                    ?.script
                    ?.takeIf { it.isFile }
                    ?.let { return it }
                gameDir.listFiles()
                    ?.firstOrNull { it.isFile && it.name.equals("AliceCN.ain", ignoreCase = true) }
                    ?.let { return it }
            }
            System4BootEntry.bootConfigurations(gameDir)
                .firstOrNull { isDsrTarget || System4BootEntry.iniUsesDaiSengokuSaveFolder(it.ini) != true }
                ?.script
                ?.takeIf { it.isFile }
                ?.let { return it }
            val regularFiles = gameDir.listFiles()?.filter { it.isFile && !it.name.startsWith(".") }.orEmpty()
            return regularFiles
                .filter {
                    val lower = it.name.lowercase(Locale.ROOT)
                    lower.endsWith(".ain") && lower != "system39.ain"
                }
                .sortedBy { it.name }
                .firstOrNull()
        }

        @JvmStatic
        fun resolveAinFileForTarget(appCtx: Context, target: SaveTarget): File? {
            val gameDir = target.externalGameDir ?: return null
            val isDsrTarget = target.dirName.endsWith(Item.DAISENGOKU_SAVE_DIR_SUFFIX)
            val launchTarget = if (isDsrTarget) null else System4BootEntry.resolveLaunchTarget(appCtx, gameDir)
            return resolveAinFile(gameDir, launchTarget, isDsrTarget)
        }

        private fun copyExportFileStatic(
            context: Context,
            srcFile: File,
            outStream: java.io.OutputStream,
            asPc: Boolean,
            ainPath: String? = null,
            onPcOutputFile: ((File) -> Unit)? = null
        ): Boolean {
            if (asPc) {
                val (staged, converted) = GameModifierBridge.stageSaveFileForPc(srcFile, context.cacheDir, ainPath)
                try {
                    onPcOutputFile?.invoke(staged)
                    staged.inputStream().buffered().use { input ->
                        input.copyTo(outStream)
                    }
                    return converted
                } finally {
                    staged.delete()
                }
            }
            srcFile.inputStream().buffered().use { input ->
                input.copyTo(outStream)
            }
            return false
        }

        private fun getOrCreateSubdirStatic(
            context: Context,
            treeUri: Uri,
            parentDocId: String,
            dirName: String
        ): String {
            val existing = listDocumentChildrenFor(context, treeUri, parentDocId)
                .firstOrNull { it.isDirectory && it.name == dirName }
            if (existing != null) return existing.documentId

            val parentUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, parentDocId)
            val createdUri = DocumentsContract.createDocument(
                context.contentResolver,
                parentUri,
                DocumentsContract.Document.MIME_TYPE_DIR,
                dirName
            ) ?: throw IOException("Failed to create directory: $dirName")
            return DocumentsContract.getDocumentId(createdUri)
        }

        @JvmStatic
        @JvmName("formatExportDoneMessage")
        internal fun formatExportDoneMessageForContext(
            context: Context,
            result: ExportResult,
            asPc: Boolean,
            defaultMsgResId: Int
        ): String {
            val base = if (asPc && result.converted > 0) {
                context.getString(R.string.save_export_pc_converted_done_msg, result.exported, result.converted)
            } else if (asPc) {
                context.getString(R.string.save_export_pc_done_msg, result.exported)
            } else {
                context.getString(defaultMsgResId, result.exported)
            }
            if (!asPc || result.xsystem4OnlyFiles.isEmpty()) return base
            val names = result.xsystem4OnlyFiles.take(5).joinToString(", ") +
                if (result.xsystem4OnlyFiles.size > 5) "…" else ""
            val notice = context.getString(
                R.string.save_export_pc_xsystem4_only_notice,
                result.xsystem4OnlyFiles.size,
                names
            )
            return "$base\n\n$notice"
        }

        private fun startRestoreBackupOp(
            appCtx: Context,
            backup: File,
            targetDir: File,
            targetDirName: String
        ): Job = launchSaveOp {
            try {
                val count = withContext(Dispatchers.IO) {
                    restoreSavesFromBackupSafely(appCtx, backup, targetDir, targetDirName)
                }
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_import_done_title),
                    appCtx.getString(R.string.save_restore_backup_done_msg, count)
                )
            } catch (e: Exception) {
                Log.e("SaveManager", "Failed to restore save backup", e)
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_import_failed_title),
                    formatArchiveImportErrorForContext(appCtx, e)
                )
            }
        }

        @JvmStatic
        fun saveImportPathsForTarget(appCtx: Context, target: SaveTarget): SaveImportPaths {
            val gameDir = target.externalGameDir
            val isDsrTarget = target.dirName.endsWith(Item.DAISENGOKU_SAVE_DIR_SUFFIX)
            if (isDsrTarget) {
                val dsrIni = gameDir?.let { dir ->
                    System4BootEntry.bootConfigurations(dir)
                        .firstOrNull { System4BootEntry.iniUsesDaiSengokuSaveFolder(it.ini) == true }
                        ?.ini
                }
                return SaveImportPaths(gameDir, dsrIni, if (dsrIni == null) "SaveDataDSR" else null)
            }
            val launchTarget = gameDir?.let { System4BootEntry.resolveLaunchTarget(appCtx, it) }
            val targetUsesDsr = gameDir != null && launchTarget != null &&
                System4BootEntry.usesDaiSengokuSaveFolder(gameDir, launchTarget)
            return if (targetUsesDsr) {
                SaveImportPaths(gameDir, null, "")
            } else {
                SaveImportPaths(gameDir, launchTarget)
            }
        }

        private fun startImportDirectoryOp(
            appCtx: Context,
            treeUri: Uri,
            target: SaveTarget
        ): Job = launchSaveOp {
            try {
                val count = withContext(Dispatchers.IO) {
                    ensureProcessStoppedOnIo(appCtx)
                    val targetDir = target.saveDir
                    targetDir.mkdirs()
                    backupSavesInDir(appCtx, targetDir, target.dirName)
                    val paths = saveImportPathsForTarget(appCtx, target)
                    val rootDocId = DocumentsContract.getTreeDocumentId(treeUri)
                    val source = paths.selectSource(
                        DocNode(rootDocId, "", true),
                        { listDocumentChildrenFor(appCtx, treeUri, it.documentId) },
                        DocNode::name,
                        DocNode::isDirectory,
                        fromArchive = false
                    )
                    ensureProcessStoppedOnIo(appCtx)
                    SaveImportPaths.ImportWrites().use { writes ->
                        val copied = copyDocumentTreeToInternalStatic(
                            appCtx, treeUri, source.root.documentId, targetDir, paths, writes
                        )
                        for (state in source.outerState) {
                            val name = paths.nameForImport(state.name, atRoot = true) ?: continue
                            val outFile = File(targetDir, name)
                            if (!isInsideStatic(targetDir, outFile)) continue
                            copyDocumentToInternalStatic(appCtx, treeUri, state, outFile, writes, fallback = true)
                        }
                        copied + writes.finishFallbacks()
                    }
                }
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_import_done_title),
                    appCtx.getString(R.string.save_import_dir_done_msg, count)
                )
            } catch (e: Exception) {
                Log.e("SaveManager", "Failed to import saves from directory", e)
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_import_failed_title),
                    formatArchiveImportErrorForContext(appCtx, e)
                )
            }
        }

        private fun startImportFilesOp(
            appCtx: Context,
            uris: List<Uri>,
            target: SaveTarget
        ): Job = launchSaveOp {
            val writes = SaveImportPaths.ImportWrites()
            try {
                val count = withContext(Dispatchers.IO) {
                    ensureProcessStoppedOnIo(appCtx)
                    val targetDir = target.saveDir
                    targetDir.mkdirs()
                    backupSavesInDir(appCtx, targetDir, target.dirName)
                    val paths = saveImportPathsForTarget(appCtx, target)
                    val rootCanonical = targetDir.canonicalFile
                    var imported = 0
                    for (uri in uris) {
                        ensureProcessStoppedOnIo(appCtx)
                        val fileName = queryDisplayNameStatic(appCtx, uri)
                            ?: "save_${System.currentTimeMillis()}.asd"
                        val safeName = paths.nameForImport(fileName, atRoot = true) ?: continue
                        if (ArchiveExtractor.isSupportedArchiveName(safeName)) {
                            imported += extractSaveArchiveToTargetStatic(appCtx, uri, targetDir, paths, writes)
                        } else {
                            val dst = File(rootCanonical, safeName).canonicalFile
                            if (!dst.path.startsWith(rootCanonical.path + File.separator)) continue
                            val tmpDst = File(rootCanonical, ".imp_${System.nanoTime()}.tmp")
                            try {
                                appCtx.contentResolver.openInputStream(uri)?.use { input ->
                                    tmpDst.outputStream().buffered().use { output ->
                                        input.copyTo(output)
                                    }
                                    writes.write(tmpDst, dst)
                                    imported++
                                }
                            } finally {
                                tmpDst.delete()
                            }
                        }
                    }
                    imported + writes.finishFallbacks()
                }
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_import_done_title),
                    appCtx.getString(R.string.save_import_files_done_msg, count)
                )
            } catch (e: Exception) {
                Log.e("SaveManager", "Failed to import save files", e)
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_import_failed_title),
                    formatArchiveImportErrorForContext(appCtx, e)
                )
            } finally {
                withContext(Dispatchers.IO + NonCancellable) { writes.close() }
            }
        }

        private fun startExportZipOp(
            appCtx: Context,
            uri: Uri,
            target: SaveTarget,
            entriesToExport: List<SaveFileEntry>,
            asPc: Boolean
        ): Job = launchSaveOp {
            try {
                val result = withContext(Dispatchers.IO) {
                    requireSafeExportDestination(appCtx, uri)
                    val ainPath = if (asPc) resolveAinFileForTarget(appCtx, target)?.absolutePath else null
                    val wrapperDir = if (asPc) {
                        saveImportPathsForTarget(appCtx, target).pcSaveFolderName ?: SaveZipLayout.defaultWrapper
                    } else {
                        SaveZipLayout.defaultWrapper
                    }
                    val relPathByFile = entriesToExport.associate { it.file to it.relativePath }
                    val xsystem4OnlyFiles = mutableListOf<String>()
                    appCtx.cacheDir.mkdirs()
                    val tmpZip = File.createTempFile("save_export_", ".zip", appCtx.cacheDir)
                    try {
                        val (count, converted) = ZipOutputStream(tmpZip.outputStream().buffered()).use { zos ->
                            SaveZipLayout.write(
                                zos,
                                entriesToExport,
                                includeMarker = !asPc,
                                wrapperDir = wrapperDir
                            ) { file, output ->
                                copyExportFileStatic(appCtx, file, output, asPc, ainPath) { exportedFile ->
                                    if (GameModifierBridge.hasXSystem4OnlyState(exportedFile)) {
                                        xsystem4OnlyFiles.add(relPathByFile[file] ?: file.name)
                                    }
                                }
                            }
                        }
                        val outStream = AppStorage.openTruncatingOutputStream(appCtx.contentResolver, uri)
                            ?: throw IOException("Failed to create target ZIP file")
                        outStream.buffered().use { out ->
                            tmpZip.inputStream().buffered().use { input ->
                                input.copyTo(out)
                            }
                        }
                        ExportResult(count, converted, xsystem4OnlyFiles)
                    } finally {
                        tmpZip.delete()
                    }
                }
                onHost { it.dismissProgress() }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_export_done_title),
                    formatExportDoneMessageForContext(
                        appCtx,
                        result,
                        asPc,
                        R.string.save_export_zip_done_msg
                    )
                )
            } catch (e: Exception) {
                Log.e("SaveManager", "Failed to export saves to ZIP", e)
                onHost { it.dismissProgress() }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_export_failed_title),
                    e.localizedMessage ?: appCtx.getString(R.string.error)
                )
            }
        }

        private fun startExportDirectoryOp(
            appCtx: Context,
            treeUri: Uri,
            target: SaveTarget,
            entriesToExport: List<SaveFileEntry>,
            asPc: Boolean
        ): Job = launchSaveOp {
            try {
                val result = withContext(Dispatchers.IO) {
                    requireSafeExportDestination(appCtx, treeUri, tree = true)
                    val ainPath = if (asPc) resolveAinFileForTarget(appCtx, target)?.absolutePath else null
                    val pcFolderName = if (asPc) saveImportPathsForTarget(appCtx, target).pcSaveFolderName else null
                    // Cache existing SAF document children per target directory so export is O(N)
                    // instead of O(N^2) ContentResolver queries.
                    class DirIndex(
                        val files: HashMap<String, String>,
                        val dirs: HashMap<String, String>
                    )
                    val dirIndexCache = HashMap<String, DirIndex>()
                    fun getDirIndex(docId: String): DirIndex {
                        return dirIndexCache.getOrPut(docId) {
                            val files = HashMap<String, String>()
                            val dirs = HashMap<String, String>()
                            for (node in listDocumentChildrenFor(appCtx, treeUri, docId)) {
                                if (node.isDirectory) {
                                    dirs.putIfAbsent(node.name, node.documentId)
                                } else {
                                    files.putIfAbsent(node.name, node.documentId)
                                }
                            }
                            DirIndex(files, dirs)
                        }
                    }
                    fun getOrCreateCachedSubdir(parentDocId: String, dirName: String): String {
                        val idx = getDirIndex(parentDocId)
                        idx.dirs[dirName]?.let { return it }
                        val parentUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, parentDocId)
                        val createdUri = DocumentsContract.createDocument(
                            appCtx.contentResolver,
                            parentUri,
                            DocumentsContract.Document.MIME_TYPE_DIR,
                            dirName
                        ) ?: throw IOException("Failed to create folder: $dirName")
                        val createdId = DocumentsContract.getDocumentId(createdUri)
                        idx.dirs[dirName] = createdId
                        dirIndexCache[createdId] = DirIndex(HashMap(), HashMap())
                        return createdId
                    }

                    val rootDocId = DocumentsContract.getTreeDocumentId(treeUri)
                    val baseDocId = if (asPc && pcFolderName != null) {
                        val pickedName = runCatching {
                            queryDisplayNameStatic(
                                appCtx,
                                DocumentsContract.buildDocumentUriUsingTree(treeUri, rootDocId)
                            )
                        }.getOrNull()?.substringAfterLast('/')?.substringAfterLast(':')
                        if (pickedName != null && pickedName.equals(pcFolderName, ignoreCase = true)) {
                            rootDocId
                        } else {
                            requireSafeExportDestination(
                                appCtx,
                                DocumentsContract.buildDocumentUriUsingTree(treeUri, rootDocId)
                            )
                            getOrCreateCachedSubdir(rootDocId, pcFolderName)
                        }
                    } else {
                        rootDocId
                    }
                    var exported = 0
                    var convCount = 0
                    val xsystem4OnlyFiles = mutableListOf<String>()
                    for (entry in entriesToExport) {
                        if (!entry.file.exists()) continue
                        val parts = entry.relativePath.split('/').filter { it.isNotEmpty() }
                        if (parts.isEmpty()) continue
                        val staged = if (asPc) {
                            GameModifierBridge.stageSaveFileForPc(entry.file, appCtx.cacheDir, ainPath)
                        } else {
                            null
                        }
                        try {
                            var parentDocId = baseDocId
                            for (i in 0 until parts.size - 1) {
                                requireSafeExportDestination(appCtx, DocumentsContract.buildDocumentUriUsingTree(treeUri, parentDocId))
                                parentDocId = getOrCreateCachedSubdir(parentDocId, parts[i])
                            }
                            val fileName = parts.last()
                            val parentIndex = getDirIndex(parentDocId)
                            val existingDocId = parentIndex.files.remove(fileName)
                            if (existingDocId != null) {
                                val existingUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, existingDocId)
                                requireSafeExportDestination(appCtx, existingUri)
                                try {
                                    DocumentsContract.deleteDocument(appCtx.contentResolver, existingUri)
                                } catch (_: Exception) {
                                }
                            }
                            val parentUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, parentDocId)
                            requireSafeExportDestination(appCtx, parentUri)
                            val newDocUri = DocumentsContract.createDocument(
                                appCtx.contentResolver,
                                parentUri,
                                "application/octet-stream",
                                fileName
                            ) ?: throw IOException("Failed to create file: $fileName")
                            val newDocId = runCatching { DocumentsContract.getDocumentId(newDocUri) }.getOrNull()
                            val sourceFile = staged?.first ?: entry.file
                            if (asPc && GameModifierBridge.hasXSystem4OnlyState(sourceFile)) {
                                xsystem4OnlyFiles.add(entry.relativePath)
                            }
                            try {
                                AppStorage.openTruncatingOutputStream(appCtx.contentResolver, newDocUri)?.use { out ->
                                    sourceFile.inputStream().buffered().use { input ->
                                        input.copyTo(out)
                                    }
                                } ?: throw IOException("Failed to write file: $fileName")
                                if (newDocId != null) {
                                    parentIndex.files[fileName] = newDocId
                                }
                            } catch (e: Exception) {
                                runCatching { DocumentsContract.deleteDocument(appCtx.contentResolver, newDocUri) }
                                throw e
                            }
                            if (staged?.second == true) {
                                convCount++
                            }
                            exported++
                        } finally {
                            staged?.first?.delete()
                        }
                    }
                    if (!asPc && exported > 0 && !getDirIndex(rootDocId).files.containsKey(SAVE_FOLDER_LAYOUT_MARKER)) {
                        val rootUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, rootDocId)
                        DocumentsContract.createDocument(
                            appCtx.contentResolver, rootUri, "application/octet-stream", SAVE_FOLDER_LAYOUT_MARKER
                        ) ?: throw IOException("Failed to mark exported save directory")
                    }
                    ExportResult(exported, convCount, xsystem4OnlyFiles)
                }
                onHost { it.dismissProgress() }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_export_done_title),
                    formatExportDoneMessageForContext(
                        appCtx,
                        result,
                        asPc,
                        R.string.save_export_dir_done_msg
                    )
                )
            } catch (e: Exception) {
                Log.e("SaveManager", "Failed to export saves to directory", e)
                onHost { it.dismissProgress() }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_export_failed_title),
                    e.localizedMessage ?: appCtx.getString(R.string.error)
                )
            }
        }

        private fun startExportSingleFileOp(
            appCtx: Context,
            target: SaveTarget,
            srcFile: File,
            destUri: Uri,
            asPc: Boolean
        ): Job = launchSaveOp {
            try {
                val hasXSystem4OnlyState = withContext(Dispatchers.IO) {
                    requireSafeExportDestination(appCtx, destUri)
                    val ainPath = if (asPc) resolveAinFileForTarget(appCtx, target)?.absolutePath else null
                    val staged = if (asPc) {
                        GameModifierBridge.stageSaveFileForPc(srcFile, appCtx.cacheDir, ainPath)
                    } else {
                        null
                    }
                    try {
                        val sourceFile = staged?.first ?: srcFile
                        val xsystem4Only = asPc && GameModifierBridge.hasXSystem4OnlyState(sourceFile)
                        AppStorage.openTruncatingOutputStream(appCtx.contentResolver, destUri)?.use { out ->
                            sourceFile.inputStream().buffered().use { input ->
                                input.copyTo(out)
                            }
                        } ?: throw IOException("Failed to write target file")
                        xsystem4Only
                    } finally {
                        staged?.first?.delete()
                    }
                }
                onHost { it.dismissProgress() }
                if (hasXSystem4OnlyState) {
                    hostMessage(
                        appCtx,
                        appCtx.getString(R.string.save_export_done_title),
                        appCtx.getString(R.string.save_export_single_xsystem4_only_notice, srcFile.name)
                    )
                } else {
                    Toast.makeText(
                        appCtx,
                        appCtx.getString(R.string.save_file_exported_toast, srcFile.name),
                        Toast.LENGTH_SHORT
                    ).show()
                }
            } catch (e: Exception) {
                onHost { it.dismissProgress() }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_export_failed_title),
                    e.localizedMessage ?: appCtx.getString(R.string.error)
                )
            }
        }

        private fun requireSafeExportDestination(context: Context, uri: Uri, tree: Boolean = false) {
            if (AppStorage.isSharedSaveDocument(context, uri, tree)) {
                throw IOException(context.getString(R.string.save_export_live_directory_error))
            }
        }

        private fun startClearSavesOp(
            appCtx: Context,
            targetDir: File,
            targetDirName: String
        ): Job = launchSaveOp {
            try {
                withContext(Dispatchers.IO) {
                    ensureProcessStoppedOnIo(appCtx)
                    if (hasExistingSavesInDir(targetDir)) {
                        val backup = backupSavesInDir(appCtx, targetDir, targetDirName)
                        if (backup == null || !backup.isFile || backup.length() <= 0L) {
                            throw IOException(
                                GamepadBridge.tr(
                                    appCtx,
                                    "清空前自动备份失败，已中止删除",
                                    "消去前の自動バックアップに失敗したため中止しました",
                                    "Automatic backup failed; aborted clearing saves"
                                )
                            )
                        }
                    }
                    ensureProcessStoppedOnIo(appCtx)
                    SaveBackupRestore.clearSaveFiles(targetDir)
                }
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                Toast.makeText(appCtx, R.string.save_cleared_toast, Toast.LENGTH_SHORT).show()
            } catch (e: Exception) {
                Log.e("SaveManager", "Failed to clear saves", e)
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.error),
                    formatArchiveImportErrorForContext(appCtx, e)
                )
            }
        }

        internal data class AllCgImportResult(
            val installedCount: Int,
            val backedUp: Boolean
        )

        @JvmStatic
        @JvmOverloads
        @JvmName("importAllCgSaveOnIo")
        @Throws(IOException::class)
        internal fun importAllCgSaveOnIo(
            appCtx: Context,
            pack: AllCgSavePack,
            targetDir: File,
            targetDirName: String,
            onInstalling: () -> Unit = {}
        ): AllCgImportResult {
            if (!AppSettings.isOnlineInstallEnabled(appCtx)) {
                throw IOException(appCtx.getString(R.string.save_all_cg_online_disabled))
            }
            appCtx.cacheDir.mkdirs()
            val tmpZip = File(appCtx.cacheDir, ".allcg_${System.nanoTime()}.zip")
            val stagingDir = File(appCtx.cacheDir, ".allcg_staging_${System.nanoTime()}")
            try {
                AllCgSaveManager.downloadAndVerifyPack(pack, tmpZip)
                onInstalling()
                AllCgSaveManager.extractVerifiedZipToStaging(tmpZip, stagingDir)
                ensureProcessStoppedOnIo(appCtx)
                targetDir.mkdirs()
                val backedUp = if (hasExistingSavesInDir(targetDir)) {
                    val backup = backupSavesInDir(appCtx, targetDir, targetDirName)
                    if (backup == null || !backup.isFile || backup.length() <= 0L) {
                        throw IOException(appCtx.getString(R.string.save_all_cg_backup_failed))
                    }
                    true
                } else {
                    false
                }
                ensureProcessStoppedOnIo(appCtx)
                val mirrorExistingSaveData = AllCgSaveManager.canonicalSlug(pack.gameId) == GameCatalog.ID_RANCE10
                val count = AllCgSaveManager.installVerifiedStagingIntoSaveDir(
                    stagingDir = stagingDir,
                    saveDir = targetDir,
                    mirrorExistingSaveData = mirrorExistingSaveData
                )
                return AllCgImportResult(installedCount = count, backedUp = backedUp)
            } finally {
                tmpZip.delete()
                stagingDir.deleteRecursively()
            }
        }

        private fun startImportAllCgSaveOp(
            appCtx: Context,
            pack: AllCgSavePack,
            target: SaveTarget
        ): Job = launchSaveOp {
            try {
                val result = withContext(Dispatchers.IO) {
                    importAllCgSaveOnIo(
                        appCtx = appCtx,
                        pack = pack,
                        targetDir = target.saveDir,
                        targetDirName = target.dirName,
                        onInstalling = {
                            opScope.launch {
                                onHost { host ->
                                    if (host.progressDialog?.isShowing == true) {
                                        host.showProgress(appCtx.getString(R.string.save_all_cg_progress_install))
                                    }
                                }
                            }
                        }
                    )
                }
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                val doneMsg = if (result.backedUp) {
                    appCtx.getString(R.string.save_all_cg_done_backed_up, result.installedCount)
                } else {
                    appCtx.getString(R.string.save_all_cg_done_msg, result.installedCount)
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_import_done_title),
                    doneMsg
                )
            } catch (e: Exception) {
                Log.e("SaveManager", "Failed to import online all-CG save", e)
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.save_import_failed_title),
                    formatArchiveImportErrorForContext(appCtx, e)
                )
            }
        }

        private fun startResolveWebDavConflictOp(
            appCtx: Context,
            target: SaveTarget,
            relativePath: String,
            keepLocal: Boolean
        ): Job = launchSaveOp {
            try {
                withContext(Dispatchers.IO) {
                    ensureProcessStoppedOnIo(appCtx)
                    if (keepLocal) {
                        WebDavSaveSync.resolveConflictKeepLocal(appCtx, target.saveDir, relativePath)
                    } else {
                        WebDavSaveSync.resolveConflictKeepCloud(appCtx, target.saveDir, relativePath)
                    }
                }
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                val doneMsg = if (keepLocal) {
                    appCtx.getString(R.string.webdav_conflict_resolved_local, relativePath)
                } else {
                    appCtx.getString(R.string.webdav_conflict_resolved_cloud, relativePath)
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.webdav_conflicts_dialog_title),
                    doneMsg
                )
            } catch (e: Exception) {
                Log.e("SaveManager", "Failed to resolve WebDAV conflict", e)
                onHost {
                    it.dismissProgress()
                    it.refreshFileList()
                }
                hostMessage(
                    appCtx,
                    appCtx.getString(R.string.webdav_conflicts_dialog_title),
                    appCtx.getString(
                        R.string.webdav_conflict_resolve_failed,
                        e.localizedMessage ?: appCtx.getString(R.string.error)
                    )
                )
            }
        }
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private val loader = SaveScreenLoader(scope)
    private var firstResume = true
    private var restoredTargetDir: String? = null
    private var activeJob: Job?
        get() = opJob
        set(value) { opJob = value }
    private var progressDialog: Dialog? = null
    private val trackedDialogs = mutableListOf<Dialog>()

    private var scopedGameId: String? = null
    private var currentAccentColor: Int? = null
    private lateinit var currentTarget: SaveTarget
    private lateinit var adapter: SaveFileAdapter
    private var currentEntries: List<SaveFileEntry> = emptyList()
    private var currentWebDavConflicts: List<WebDavSaveSync.ConflictEntry> = emptyList()
    private var pendingSingleExportFile: File? = null
    private var pendingSingleExportAsPc: Boolean = false
    private var pendingExportAsPc: Boolean = false
    private var allCgFetchJob: Job? = null
    private var currentAllCgSlug: String? = null
    private var currentAllCgPack: AllCgSavePack? = null

    override fun activeGameAccentColor(): Int? =
        currentAccentColor ?: scopedGameId?.let { GameCatalog.descriptorFor(this, it).accentColor }

    private fun <T : Dialog> trackDialog(dlg: T): T {
        HighRefreshRate.apply(dlg)
        if (dlg is AlertDialog) {
            activeGameAccentColor()?.let { UiKit.tintAlertDialog(dlg, it) }
        }
        trackedDialogs.removeAll { !it.isShowing }
        trackedDialogs.add(dlg)
        return dlg
    }

    private fun dismissTrackedDialogs() {
        for (dlg in trackedDialogs.toList()) {
            if (dlg.isShowing) {
                try {
                    dlg.dismiss()
                } catch (_: Throwable) {
                }
            }
        }
        trackedDialogs.clear()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_save_manager)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        scopedGameId = intent.getStringExtra(EXTRA_GAME_ID)?.takeIf { it.isNotBlank() }
        scopedGameId?.let { gid ->
            val desc = GameCatalog.descriptorFor(this, gid)
            title = "${desc.title} · ${getString(R.string.action_save_manager)}"
        }

        adapter = SaveFileAdapter(this, emptyList())
        val listView = findViewById<ListView>(R.id.save_file_list)
        // The info card and its buttons scroll with the list as its header. It has to be
        // added before the adapter is set; its views are then found by findViewById() as usual.
        listView.addHeaderView(
            layoutInflater.inflate(R.layout.save_manager_header, listView, false), null, false
        )
        listView.adapter = adapter
        scopedGameId?.let { applyThemeAccent(GameCatalog.descriptorFor(this, it).accentColor) }

        liveHostRef = java.lang.ref.WeakReference(this)
        if (savedInstanceState != null) {
            pendingExportAsPc = savedInstanceState.getBoolean(STATE_EXPORT_AS_PC, false)
            pendingSingleExportFile = savedInstanceState.getString(STATE_SINGLE_EXPORT_FILE)
                ?.let { File(AppStorage.resolveSavePath(this, it)) }
            pendingSingleExportAsPc = savedInstanceState.getBoolean(STATE_SINGLE_EXPORT_AS_PC, false)
        }
        restoredTargetDir = savedInstanceState?.getString(STATE_TARGET_DIR)
        if (opJob?.isActive == true) {
            showProgress(opProgressMessage ?: getString(R.string.action_save_manager))
        }

        findViewById<View>(R.id.btn_switch_game).setOnClickListener { showSwitchTargetDialog() }
        findViewById<View>(R.id.btn_import_saves).setOnClickListener {
            ensureGameNotRunning(this) { showImportDialog() }
        }
        findViewById<View>(R.id.btn_export_saves).setOnClickListener { showExportDialog() }
        findViewById<View>(R.id.btn_clear_saves).setOnClickListener {
            ensureGameNotRunning(this) { showClearSavesDialog() }
        }
        findViewById<View>(R.id.btn_webdav_conflicts).setOnClickListener {
            if (!::currentTarget.isInitialized || activeJob?.isActive == true || loader.isLoading) {
                return@setOnClickListener
            }
            if (currentWebDavConflicts.isEmpty()) return@setOnClickListener
            val target = currentTarget
            val conflicts = currentWebDavConflicts
            ensureGameNotRunning(this) { showWebDavConflictsDialog(target, conflicts) }
        }
        findViewById<View>(R.id.btn_online_all_cg_save).setOnClickListener {
            val pack = currentAllCgPack ?: return@setOnClickListener
            if (!::currentTarget.isInitialized || activeJob?.isActive == true || loader.isLoading) {
                return@setOnClickListener
            }
            val target = currentTarget
            ensureGameNotRunning(this) { showAllCgSaveConfirmDialog(pack, target) }
        }

        listView.setOnItemClickListener { _, _, pos, _ ->
            val index = pos - listView.headerViewsCount
            if (!loader.isLoading && index in 0 until adapter.count) {
                showSingleFileManageDialog(adapter.getItem(index))
            }
        }

        loadFileList(cleanInterruptedImports = opJob?.isActive != true)
    }

    override fun onResume() {
        super.onResume()
        liveHostRef = java.lang.ref.WeakReference(this)
        if (!firstResume && !loader.isLoading) refreshFileList()
        firstResume = false
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putString(
            STATE_TARGET_DIR,
            if (::currentTarget.isInitialized) currentTarget.dirName else restoredTargetDir
        )
        outState.putBoolean(STATE_EXPORT_AS_PC, pendingExportAsPc)
        pendingSingleExportFile?.let { outState.putString(STATE_SINGLE_EXPORT_FILE, it.absolutePath) }
        outState.putBoolean(STATE_SINGLE_EXPORT_AS_PC, pendingSingleExportAsPc)
    }

    override fun onDestroy() {
        if (liveHostRef?.get() === this) {
            liveHostRef = null
        }
        dismissProgress()
        dismissTrackedDialogs()
        allCgFetchJob?.cancel()
        scope.cancel()
        super.onDestroy()
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            finish()
            return true
        }
        return super.onOptionsItemSelected(item)
    }


    private fun refreshFileList() {
        loadFileList(target = if (::currentTarget.isInitialized) currentTarget else null)
    }

    private data class FileListSnapshot(
        val target: SaveTarget,
        val entries: List<SaveFileEntry>,
        val webDavConflicts: List<WebDavSaveSync.ConflictEntry>,
        val accentColor: Int,
        val resolvedGameId: String?,
        val targetChoices: List<Pair<SaveTarget, String>>?
    )

    private fun loadFileList(
        target: SaveTarget? = null,
        preferredDir: String? = if (::currentTarget.isInitialized) currentTarget.dirName else restoredTargetDir,
        cleanInterruptedImports: Boolean = false,
        showPicker: Boolean = false
    ) {
        val summary = findViewById<TextView>(R.id.save_target_summary)
        val initial = !::currentTarget.isInitialized
        if (initial) summary.setText(R.string.loading_game)
        setSaveActionsEnabled(false)
        loader.load(
            read = {
                if (cleanInterruptedImports) {
                    filesDir.listFiles()?.filter { it.name.startsWith(SAVE_IMPORT_TMP_PREFIX) }
                        ?.forEach { it.deleteRecursively() }
                }
                val effectivePreferred = preferredDir ?: intent.getStringExtra(EXTRA_DIR_NAME)
                val directTarget = if (target == null && !showPicker) {
                    resolveDirectSaveTarget(
                        this, scopedGameId, effectivePreferred,
                        resolveInstallAlias = preferredDir == null
                    )
                } else null
                val discovery = if (target == null && directTarget == null) {
                    discoverSaveTargets(
                        this, scopedGameId, effectivePreferred,
                        resolveInstallAlias = preferredDir == null
                    )
                } else null
                val selected = target ?: directTarget ?: checkNotNull(discovery).selected
                val entries = readSaveFiles(selected)
                val webDavConflicts = WebDavSaveSync.listConflicts(this, selected.saveDir)
                val resolvedGameId = scopedGameId?.takeIf { it.isNotBlank() }
                    ?: GameCatalog.classifyDirectory(
                        gameDir = selected.externalGameDir,
                        dirName = selected.dirName,
                        saveDir = selected.saveDir,
                        displayName = selected.displayName
                    )
                val accent = UiKit.resolveGameAccentColor(
                    this, resolvedGameId, selected.externalGameDir, selected.dirName, selected.saveDir
                )
                val choices = if (showPicker) checkNotNull(discovery).all.map { choice ->
                    val count = choice.saveDir.walkTopDown()
                        .count { it.isFile && !it.name.startsWith(".") && !it.name.startsWith("crash") }
                    choice to getString(R.string.save_dir_item_count, choice.displayName, count)
                } else null
                FileListSnapshot(selected, entries, webDavConflicts, accent, resolvedGameId, choices)
            },
            render = { snapshot ->
                if (!isFinishing && !isDestroyed) {
                    currentTarget = snapshot.target
                    renderFileList(snapshot.entries, snapshot.webDavConflicts, snapshot.accentColor)
                    setSaveActionsEnabled(opJob?.isActive != true)
                    refreshAllCgSaveAvailability(snapshot.resolvedGameId)
                    snapshot.targetChoices?.let { showSwitchTargetDialog(it) }
                }
            },
            onError = {
                if (!isFinishing && !isDestroyed) {
                    if (initial) summary.setText(R.string.error)
                    else setSaveActionsEnabled(true)
                    Toast.makeText(this, R.string.error, Toast.LENGTH_SHORT).show()
                }
            }
        )
    }

    private fun setSaveActionsEnabled(enabled: Boolean) {
        listOf(R.id.btn_switch_game, R.id.btn_import_saves, R.id.btn_export_saves, R.id.btn_clear_saves)
            .forEach { findViewById<View>(it).isEnabled = enabled }
        listOf(R.id.btn_webdav_conflicts, R.id.btn_online_all_cg_save).forEach { id ->
            findViewById<View>(id)?.let { card ->
                card.isEnabled = enabled
                card.alpha = if (enabled) 1f else 0.5f
            }
        }
    }

    private fun readSaveFiles(target: SaveTarget): List<SaveFileEntry> {
        val saveDir = target.saveDir
        saveDir.mkdirs()
        saveImportPathsForTarget(this, target).migrateExistingSaves(saveDir)

        val list = mutableListOf<SaveFileEntry>()
        collectSaveFiles(saveDir, saveDir, list)
        list.sortWith(compareBy<SaveFileEntry> {
            when {
                it.file.name.equals("GlobalSave.asd", true) ||
                    it.file.name.equals("GlobalSaveData.asd", true) -> 0
                it.file.name.equals("Collection.asd", true) -> 1
                it.file.name.endsWith(".asd", true) || it.file.name.endsWith(".sav", true) -> 2
                it.file.name.endsWith(".log", true) -> 4
                else -> 3
            }
        }.thenByDescending { it.lastModified }.thenBy { it.relativePath })
        return list
    }

    private fun renderFileList(
        list: List<SaveFileEntry>,
        webDavConflicts: List<WebDavSaveSync.ConflictEntry>,
        accent: Int
    ) {
        applyThemeAccent(accent)
        currentEntries = list
        currentWebDavConflicts = webDavConflicts
        adapter.update(list)

        val totalBytes = list.sumOf { it.sizeBytes }
        findViewById<TextView>(R.id.save_target_title).text =
            getString(R.string.save_manager_current_dir, currentTarget.dirName)
        findViewById<TextView>(R.id.save_target_summary).text =
            getString(R.string.save_manager_dir_summary, list.size, formatFileSize(totalBytes))

        val conflictCard = findViewById<View>(R.id.btn_webdav_conflicts)
        if (webDavConflicts.isEmpty()) {
            conflictCard?.visibility = View.GONE
        } else {
            findViewById<TextView>(R.id.webdav_conflicts_title)?.text =
                getString(R.string.webdav_conflicts_banner_title, webDavConflicts.size)
            conflictCard?.visibility = View.VISIBLE
        }

        val emptyView = findViewById<TextView>(R.id.save_empty_view)
        if (list.isEmpty()) {
            UiKit.bindEmptyState(emptyView, R.drawable.ic_folder_open, getString(R.string.save_manager_empty))
            emptyView.visibility = View.VISIBLE
        } else {
            emptyView.visibility = View.GONE
        }
    }

    private fun applyThemeAccent(accent: Int) {
        currentAccentColor = accent
        adapter.accentColor = accent
        findViewById<View>(R.id.save_header_card)?.background =
            UiKit.accentCard(this, accent, R.dimen.ui_radius_card, clickable = false)
        listOf(R.id.btn_import_saves, R.id.btn_export_saves, R.id.btn_switch_game).forEach { id ->
            findViewById<Button>(id)?.let { UiKit.styleTonalAccentButton(it, accent) }
        }
        findViewById<Button>(R.id.btn_clear_saves)?.let { UiKit.styleWhiteDangerButton(it) }
        val warningColor = getColor(R.color.tone_warning_fg)
        findViewById<View>(R.id.btn_webdav_conflicts)?.background =
            UiKit.accentCard(this, warningColor, R.dimen.ui_radius_row, clickable = true)
        findViewById<ImageView>(R.id.webdav_conflicts_icon)?.setImageDrawable(
            UiKit.tonalIcon(this, R.drawable.ic_cloud_sync, warningColor)
        )
        findViewById<View>(R.id.btn_online_all_cg_save)?.background =
            UiKit.accentCard(this, accent, R.dimen.ui_radius_row, clickable = true)
        findViewById<ImageView>(R.id.all_cg_save_icon)?.setImageDrawable(
            UiKit.tonalIcon(this, R.drawable.ic_cloud_download, accent)
        )
    }

    private fun showWebDavConflictsDialog(
        target: SaveTarget,
        conflicts: List<WebDavSaveSync.ConflictEntry>
    ) {
        if (activeJob?.isActive == true || conflicts.isEmpty()) return
        if (conflicts.size == 1) {
            showResolveWebDavConflictDialog(target, conflicts[0])
            return
        }
        val labels = conflicts.map { it.relativePath }.toTypedArray()
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.webdav_conflicts_dialog_title)
                .setItems(labels) { _, which ->
                    showResolveWebDavConflictDialog(target, conflicts[which])
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun showResolveWebDavConflictDialog(
        target: SaveTarget,
        entry: WebDavSaveSync.ConflictEntry
    ) {
        if (activeJob?.isActive == true) return
        val accent = activeGameAccentColor() ?: UiKit.primaryColor(this)
        val padH = UiKit.dpInt(this, 20)
        val padV = UiKit.dpInt(this, 12)
        val gap = UiKit.dpInt(this, 10)
        val btnHeight = UiKit.dpInt(this, 44)
        val btnPadH = UiKit.dpInt(this, 14)

        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(padH, padV, padH, UiKit.dpInt(this@SaveManagerActivity, 4))
        }
        container.addView(TextView(this).apply {
            text = getString(R.string.webdav_conflict_resolve_msg, entry.relativePath)
            textSize = 14f
            setTextColor(getColor(R.color.ui_text_primary))
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        })

        val keepLocalBtn = Button(this).apply {
            id = R.id.btn_webdav_conflict_keep_local
            setText(R.string.webdav_conflict_keep_local)
            isAllCaps = false
            gravity = Gravity.CENTER
            minHeight = btnHeight
            setPadding(btnPadH, UiKit.dpInt(this@SaveManagerActivity, 8), btnPadH, UiKit.dpInt(this@SaveManagerActivity, 8))
            UiKit.styleFilledAccentButton(this, accent)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = UiKit.dpInt(this@SaveManagerActivity, 16) }
        }
        val keepCloudBtn = Button(this).apply {
            id = R.id.btn_webdav_conflict_keep_cloud
            setText(R.string.webdav_conflict_keep_cloud)
            isAllCaps = false
            gravity = Gravity.CENTER
            minHeight = btnHeight
            setPadding(btnPadH, UiKit.dpInt(this@SaveManagerActivity, 8), btnPadH, UiKit.dpInt(this@SaveManagerActivity, 8))
            UiKit.styleTonalAccentButton(this, accent)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = gap }
        }
        container.addView(keepLocalBtn)
        container.addView(keepCloudBtn)

        val dlg = trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.webdav_conflicts_dialog_title)
                .setView(container)
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
        keepLocalBtn.setOnClickListener {
            dlg.dismiss()
            ensureGameNotRunning(this) { runResolveWebDavConflict(target, entry, keepLocal = true) }
        }
        keepCloudBtn.setOnClickListener {
            dlg.dismiss()
            ensureGameNotRunning(this) { runResolveWebDavConflict(target, entry, keepLocal = false) }
        }
    }

    private fun runResolveWebDavConflict(
        target: SaveTarget,
        entry: WebDavSaveSync.ConflictEntry,
        keepLocal: Boolean
    ) {
        if (activeJob?.isActive == true) return
        val appCtx = AppSettings.wrapThemeContext(applicationContext)
        setSaveActionsEnabled(false)
        showProgress(getString(R.string.webdav_conflict_resolving))
        activeJob = startResolveWebDavConflictOp(appCtx, target, entry.relativePath, keepLocal)
    }

    private fun refreshAllCgSaveAvailability(gameId: String?) {
        val card = findViewById<View>(R.id.btn_online_all_cg_save) ?: return
        val slug = AllCgSaveManager.canonicalSlug(gameId)
        if (!AppSettings.isOnlineInstallEnabled(this) || slug == null || slug.startsWith(GameCatalog.PREFIX_CUSTOM)) {
            allCgFetchJob?.cancel()
            allCgFetchJob = null
            currentAllCgSlug = null
            currentAllCgPack = null
            card.visibility = View.GONE
            return
        }
        if (currentAllCgSlug != slug) {
            allCgFetchJob?.cancel()
            currentAllCgSlug = slug
            currentAllCgPack = null
            card.visibility = View.GONE
        }
        val appCtx = applicationContext
        allCgFetchJob?.cancel()
        allCgFetchJob = scope.launch {
            val manifest = withContext(Dispatchers.IO) {
                runCatching { AllCgSaveManager.fetchManifest(appCtx) }.getOrNull()
            }
            if (isFinishing || isDestroyed || currentAllCgSlug != slug) return@launch
            val pack = manifest?.findPack(slug)
            if (pack == null || !AppSettings.isOnlineInstallEnabled(this@SaveManagerActivity)) {
                currentAllCgPack = null
                card.visibility = View.GONE
                return@launch
            }
            currentAllCgPack = pack
            bindAllCgSaveCard(pack)
            card.visibility = View.VISIBLE
        }
    }

    private fun bindAllCgSaveCard(pack: AllCgSavePack) {
        val subtitleView = findViewById<TextView>(R.id.all_cg_save_subtitle) ?: return
        val sizeStr = formatFileSize(pack.size)
        subtitleView.text = if (pack.source.isNotBlank()) {
            getString(R.string.save_all_cg_subtitle, pack.source, pack.fileCount, sizeStr)
        } else {
            getString(R.string.save_all_cg_subtitle_no_source, pack.fileCount, sizeStr)
        }
        activeGameAccentColor()?.let { accent ->
            findViewById<View>(R.id.btn_online_all_cg_save)?.background =
                UiKit.accentCard(this, accent, R.dimen.ui_radius_row, clickable = true)
            findViewById<ImageView>(R.id.all_cg_save_icon)?.setImageDrawable(
                UiKit.tonalIcon(this, R.drawable.ic_cloud_download, accent)
            )
        }
    }

    private fun showAllCgSaveConfirmDialog(pack: AllCgSavePack, target: SaveTarget) {
        if (activeJob?.isActive == true) return
        val sourceLabel = pack.source.ifBlank { getString(R.string.save_all_cg_default_source) }
        val message = getString(
            R.string.save_all_cg_confirm_msg,
            sourceLabel,
            pack.fileCount,
            formatFileSize(pack.size)
        )
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_all_cg_title)
                .setMessage(message)
                .setPositiveButton(R.string.save_all_cg_confirm_btn) { _, _ ->
                    ensureGameNotRunning(this) { runAllCgSaveImport(pack, target) }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun runAllCgSaveImport(pack: AllCgSavePack, target: SaveTarget) {
        if (activeJob?.isActive == true) return
        if (!AppSettings.isOnlineInstallEnabled(this)) {
            Toast.makeText(this, R.string.save_all_cg_online_disabled, Toast.LENGTH_SHORT).show()
            return
        }
        val appCtx = AppSettings.wrapThemeContext(applicationContext)
        setSaveActionsEnabled(false)
        showProgress(getString(R.string.save_all_cg_progress_download))
        activeJob = startImportAllCgSaveOp(appCtx, pack, target)
    }

    private fun collectSaveFiles(root: File, current: File, out: MutableList<SaveFileEntry>) {
        val children = current.listFiles() ?: return
        for (child in children) {
            if (child.name.startsWith(".")) continue
            if (child.isDirectory) {
                collectSaveFiles(root, child, out)
            } else if (child.isFile) {
                val rel = child.relativeTo(root).path.replace('\\', '/')
                out.add(
                    SaveFileEntry(
                        file = child,
                        relativePath = rel,
                        sizeBytes = child.length(),
                        lastModified = child.lastModified(),
                        tag = classifySaveFile(child.name)
                    )
                )
            }
        }
    }

    private fun classifySaveFile(name: String): String {
        val lower = ArchiveExtractor.repairSjisAsGbkMojibake(name).lowercase(Locale.ROOT)
        return when {
            lower == "globalsave.asd" || lower == "globalsavedata.asd" ||
                lower == "afcommon.asd" || lower.endsWith("_afcommon.asd") ||
                lower == "nightrafcommon.asd" || lower == "commongamedata.asd" ||
                lower == "nightrcommongamedata.asd" || lower == "progress.asd" ||
                lower == "妻しぼりsys.asd" || lower == "tsumashiborisys.asd" ||
                lower == "共有.asd" || lower.endsWith("_共有.asd") -> getString(R.string.save_tag_global)
            lower == "collection.asd" || lower == "esca.sav" || lower == "pc3.sav" ||
                lower.endsWith("_pc3.sav") || lower == "tuma3extra.sav" ||
                lower.endsWith("_extra.sav") || lower.endsWith("_collection.sav") -> getString(R.string.save_tag_collection)
            lower == "msgskip.asd" || lower == "已读文本跳过.asd" ||
                lower == "既読スキップ.asd" || lower == "msgskipflag.sav" ||
                lower.endsWith(".msgskip") ->
                getString(R.string.save_tag_msgskip)
            lower == "afcgmode.asd" || lower == "afbgmmode.asd" || lower == "afmemmode.asd" ||
                lower.endsWith("_afcgmode.asd") || lower.endsWith("_afbgmmode.asd") ||
                lower.endsWith("_afmemmode.asd") || lower == "nightrafcgmode.asd" ||
                lower == "nightrafbgmmode.asd" || lower == "nightrafmemmode.asd" ||
                lower == "memmodeinfo.asd" || lower == "nightrmemmodeinfo.asd" ||
                lower == "ｃｇモード.asd" || lower == "回想モード.asd" || lower == "音楽モード.asd" ||
                lower.endsWith("_ｃｇモード.asd") || lower.endsWith("_回想モード.asd") ||
                lower.endsWith("_音楽モード.asd") -> getString(R.string.save_tag_afcg)
            lower == "gameenquete.asd" || lower == "escaenquete.sav" ||
                lower == "pc3enquete.sav" || lower.endsWith("_pc3enquete.sav") ||
                lower == "tuma3enquete.sav" || lower.endsWith("_enquete.sav") -> getString(R.string.save_tag_enquete)
            lower == "commonsystemdata.sav" || GameCatalog.isHarukaSystemSaveFileName(name) ||
                lower == "afconfig.asd" || lower == "afinfo.asd" ||
                lower.endsWith("_afconfig.asd") || lower.endsWith("_afinfo.asd") ||
                lower == "nightrafconfig.asd" || lower == "nightrafinfo.asd" ||
                lower == "escauser.sav" || lower == "pc3user.sav" || lower == "pc3conf.sav" ||
                lower.endsWith("_pc3user.sav") || lower.endsWith("_pc3conf.sav") ||
                lower == "tuma3user.sav" || lower.endsWith("_user.sav") ||
                lower == "システム共通データ.asd" || lower.endsWith("_システム共通データ.asd") ||
                lower == "config.asd" || lower == "joypad.asd" ||
                lower == "keyfile.dat" ||
                lower == "3dsetting.asd" || lower == "volume.sav" ->
                getString(R.string.save_tag_common)
            lower.endsWith(".asd") || lower.endsWith(".sav") || lower.endsWith(".rsm") ||
                lower.endsWith(".vsf") -> getString(R.string.save_tag_progress)
            lower.endsWith(".qnt") || lower.endsWith(".png") -> getString(R.string.save_tag_thumbnail)
            lower.endsWith(".log") -> getString(R.string.save_tag_log)
            else -> getString(R.string.save_tag_other)
        }
    }

    private fun showSwitchTargetDialog() {
        loadFileList(showPicker = true)
    }

    private fun showSwitchTargetDialog(choices: List<Pair<SaveTarget, String>>) {
        val labels = choices.map { it.second } + getString(R.string.save_dir_new_option)
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_dir_select_title)
                .setItems(labels.toTypedArray()) { _, which ->
                    if (which == choices.size) {
                        showCreateTargetDialog()
                    } else {
                        loadFileList(target = choices[which].first)
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun showCreateTargetDialog() {
        val defaultPrefix = scopedGameId?.let { GameCatalog.descriptorFor(this, it).defaultDirName } ?: "Rance10"
        val input = EditText(this).apply {
            inputType = InputType.TYPE_CLASS_TEXT
            hint = getString(R.string.save_dir_create_hint)
            setText(defaultPrefix)
        }
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_dir_create_title)
                .setView(UiKit.dialogContent(this, input))
                .setPositiveButton(R.string.ok) { _, _ ->
                    val rawName = input.text.toString().trim()
                    val safeName = rawName.replace(Regex("[\\\\/:*?\"<>|]"), "_")
                    if (safeName.isEmpty() || safeName.startsWith(".")) {
                        Toast.makeText(this, R.string.save_dir_invalid_name, Toast.LENGTH_SHORT).show()
                        return@setPositiveButton
                    }
                    val newDir = AppStorage.saveDir(this, safeName)
                    newDir.mkdirs()
                    loadFileList(preferredDir = safeName)
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun showImportDialog() {
        if (activeJob?.isActive == true) return
        val latestBackup = listSaveBackupsFor(this, currentTarget.dirName).firstOrNull()
        val options = mutableListOf(
            getString(R.string.save_import_opt_files),
            getString(R.string.save_import_opt_dir)
        )
        if (latestBackup != null) {
            options.add(getString(R.string.save_import_opt_restore_backup, formatBackupTime(latestBackup)))
        }
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_import_title)
                .setItems(options.toTypedArray()) { _, which ->
                    when (which) {
                        0 -> confirmImportOverwrite { chooseImportFiles() }
                        1 -> confirmImportOverwrite { chooseImportDirectory() }
                        2 -> latestBackup?.let { confirmRestoreBackup(it) }
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    /** Importing overwrites same-named saves; say so (and that a backup is made) first. */
    private fun confirmImportOverwrite(proceed: () -> Unit) {
        if (!hasExistingSavesInDir(currentTarget.saveDir)) {
            proceed()
            return
        }
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_import_title)
                .setMessage(R.string.save_import_overwrite_msg)
                .setPositiveButton(R.string.ok) { _, _ -> proceed() }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun formatBackupTime(backup: File): String =
        SimpleDateFormat("yyyy-MM-dd HH:mm", Locale.getDefault()).format(Date(backup.lastModified()))

    private fun confirmRestoreBackup(backup: File) {
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_import_title)
                .setMessage(getString(R.string.save_restore_backup_confirm_msg, formatBackupTime(backup)))
                .setPositiveButton(R.string.ok) { _, _ ->
                    ensureGameNotRunning(this) { runRestoreBackup(backup) }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun runRestoreBackup(backup: File) {
        if (activeJob?.isActive == true) return
        val target = currentTarget
        val appCtx = AppSettings.wrapThemeContext(applicationContext)
        showProgress(getString(R.string.save_progress_restore_backup))
        activeJob = startRestoreBackupOp(appCtx, backup, target.saveDir, target.dirName)
    }

    private fun entriesForExport(asPc: Boolean): List<SaveFileEntry> =
        filterEntriesForExport(currentEntries, asPc)

    private fun showExportDialog() {
        if (activeJob?.isActive == true) return
        if (currentEntries.isEmpty()) {
            Toast.makeText(this, R.string.save_export_empty_toast, Toast.LENGTH_SHORT).show()
            return
        }
        val options = arrayOf(
            getString(R.string.save_export_opt_pc_zip),
            getString(R.string.save_export_opt_pc_dir),
            getString(R.string.save_export_opt_zip),
            getString(R.string.save_export_opt_dir)
        )
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_export_title)
                .setItems(options) { _, which ->
                    when (which) {
                        0 -> chooseExportZip(asPc = true)
                        1 -> chooseExportDirectory(asPc = true)
                        2 -> chooseExportZip(asPc = false)
                        3 -> chooseExportDirectory(asPc = false)
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun launchCreateDocument(intent: Intent, requestCode: Int): Boolean {
        return try {
            startActivityForResult(intent, requestCode)
            true
        } catch (_: ActivityNotFoundException) {
            DocumentPickerLauncher.showUnavailable(this)
            false
        } catch (_: SecurityException) {
            DocumentPickerLauncher.showUnavailable(this)
            false
        }
    }

    private fun chooseImportDirectory() {
        if (!FolderPickerLauncher.launch(
                this,
                REQ_IMPORT_DIR,
                allowWrite = false,
                persistable = false
            )
        ) {
            FolderPickerLauncher.showUnavailable(this)
        }
    }

    private fun chooseImportFiles() {
        if (!DocumentPickerLauncher.launch(
                this,
                REQ_IMPORT_FILES,
                allowMultiple = true,
                fallbackChooserTitle = getString(R.string.save_chooser_import_files)
            )
        ) {
            DocumentPickerLauncher.showUnavailable(this)
        }
    }

    private fun chooseExportZip(asPc: Boolean) {
        if (entriesForExport(asPc).isEmpty()) {
            Toast.makeText(this, R.string.save_export_empty_toast, Toast.LENGTH_SHORT).show()
            return
        }
        pendingExportAsPc = asPc
        val timestamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date())
        val suffix = if (asPc) "PC_SaveData" else "SaveData"
        val defaultName = "${currentTarget.dirName}_${suffix}_${timestamp}.zip"
        val intent = Intent(Intent.ACTION_CREATE_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "application/zip"
            putExtra(Intent.EXTRA_TITLE, defaultName)
        }
        if (!launchCreateDocument(intent, REQ_EXPORT_ZIP)) {
            pendingExportAsPc = false
        }
    }

    private fun chooseExportDirectory(asPc: Boolean) {
        if (entriesForExport(asPc).isEmpty()) {
            Toast.makeText(this, R.string.save_export_empty_toast, Toast.LENGTH_SHORT).show()
            return
        }
        pendingExportAsPc = asPc
        if (!FolderPickerLauncher.launch(
                this,
                REQ_EXPORT_DIR,
                allowWrite = true,
                persistable = false
            )
        ) {
            pendingExportAsPc = false
            FolderPickerLauncher.showUnavailable(this)
        }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (resultCode != RESULT_OK || data == null) return

        scope.launch {
            loader.awaitLatest()
            if (!isFinishing && !isDestroyed && ::currentTarget.isInitialized) handlePickerResult(requestCode, data)
        }
    }

    private fun handlePickerResult(requestCode: Int, data: Intent) {
        when (requestCode) {
            REQ_IMPORT_DIR -> {
                val uri = data.data ?: return
                if (GameCatalog.isGameProcessRunning(this)) {
                    ensureGameNotRunning(this) { runImportDirectory(uri) }
                } else {
                    runImportDirectory(uri)
                }
            }
            REQ_IMPORT_FILES -> {
                val uris = mutableListOf<Uri>()
                val clipData = data.clipData
                if (clipData != null) {
                    for (i in 0 until clipData.itemCount) {
                        clipData.getItemAt(i)?.uri?.let { uris.add(it) }
                    }
                } else {
                    data.data?.let { uris.add(it) }
                }
                if (uris.isNotEmpty()) {
                    if (GameCatalog.isGameProcessRunning(this)) {
                        ensureGameNotRunning(this) { runImportFiles(uris) }
                    } else {
                        runImportFiles(uris)
                    }
                }
            }
            REQ_EXPORT_ZIP -> {
                val uri = data.data ?: return
                val asPc = pendingExportAsPc
                pendingExportAsPc = false
                runExportZip(uri, asPc)
            }
            REQ_EXPORT_DIR -> {
                val uri = data.data ?: return
                val asPc = pendingExportAsPc
                pendingExportAsPc = false
                runExportDirectory(uri, asPc)
            }
            REQ_EXPORT_SINGLE_FILE -> {
                val uri = data.data ?: return
                val srcFile = pendingSingleExportFile ?: return
                val asPc = pendingSingleExportAsPc
                pendingSingleExportFile = null
                pendingSingleExportAsPc = false
                runExportSingleFile(srcFile, uri, asPc)
            }
        }
    }

    private fun runImportDirectory(treeUri: Uri) {
        if (activeJob?.isActive == true) return
        val appCtx = AppSettings.wrapThemeContext(applicationContext)
        showProgress(getString(R.string.save_progress_import_dir))
        activeJob = startImportDirectoryOp(appCtx, treeUri, currentTarget)
    }

    private fun runImportFiles(uris: List<Uri>) {
        if (activeJob?.isActive == true) return
        val appCtx = AppSettings.wrapThemeContext(applicationContext)
        showProgress(getString(R.string.save_progress_import_files))
        activeJob = startImportFilesOp(appCtx, uris, currentTarget)
    }

    private fun runExportZip(uri: Uri, asPc: Boolean) {
        if (activeJob?.isActive == true) return
        val entriesToExport = entriesForExport(asPc)
        val appCtx = AppSettings.wrapThemeContext(applicationContext)
        showProgress(getString(R.string.save_progress_export_zip))
        activeJob = startExportZipOp(appCtx, uri, currentTarget, entriesToExport, asPc)
    }

    private fun runExportDirectory(treeUri: Uri, asPc: Boolean) {
        if (activeJob?.isActive == true) return
        val entriesToExport = entriesForExport(asPc)
        val appCtx = AppSettings.wrapThemeContext(applicationContext)
        showProgress(getString(R.string.save_progress_export_dir))
        activeJob = startExportDirectoryOp(appCtx, treeUri, currentTarget, entriesToExport, asPc)
    }

    private fun showSingleFileManageDialog(entry: SaveFileEntry) {
        val isLogFile = entry.file.name.endsWith(".log", ignoreCase = true)
        if (isLogFile) {
            val logOptions = arrayOf(
                getString(R.string.error_report_view),
                getString(R.string.error_report_share),
                getString(R.string.save_file_opt_export),
                getString(R.string.save_file_opt_delete)
            )
            trackDialog(
                AlertDialog.Builder(this)
                    .setTitle(getString(R.string.save_file_dialog_title, entry.relativePath, formatFileSize(entry.sizeBytes)))
                    .setItems(logOptions) { _, which ->
                        when (which) {
                            0 -> ErrorReportKit.showFromFile(this, entry.file)
                            1 -> ErrorReportKit.shareFromFile(this, entry.file)
                            2 -> startSingleFileExport(entry.file, mimeType = "text/plain", asPc = false)
                            3 -> ensureGameNotRunning(this) { showDeleteSingleFileDialog(entry) }
                        }
                    }
                    .setNegativeButton(R.string.cancel, null)
                    .show()
            )
            return
        }

        val items = mutableListOf<Pair<String, () -> Unit>>()
        items.add(getString(R.string.save_file_opt_export) to {
            startSingleFileExport(entry.file, mimeType = "application/octet-stream", asPc = false)
        })
        val lowerName = entry.file.name.lowercase(Locale.ROOT)
        val canExportPc = GameModifierBridge.isX4ssSaveFile(entry.file) ||
            (!isExcludedFromPcExport(entry.file.name) &&
                !lowerName.endsWith(".qnt") &&
                !lowerName.endsWith(".png"))
        if (canExportPc) {
            items.add(getString(R.string.save_file_opt_export_pc) to {
                startSingleFileExport(entry.file, mimeType = "application/octet-stream", asPc = true)
            })
        }
        items.add(getString(R.string.save_file_opt_backup) to {
            ensureGameNotRunning(this) { showDuplicateFileDialog(entry) }
        })
        items.add(getString(R.string.save_file_opt_rename) to {
            ensureGameNotRunning(this) { showRenameFileDialog(entry) }
        })
        items.add(getString(R.string.save_file_opt_delete) to {
            ensureGameNotRunning(this) { showDeleteSingleFileDialog(entry) }
        })

        val options = items.map { it.first }.toTypedArray()
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(getString(R.string.save_file_dialog_title, entry.relativePath, formatFileSize(entry.sizeBytes)))
                .setItems(options) { _, which ->
                    items[which].second()
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun startSingleFileExport(file: File, mimeType: String, asPc: Boolean) {
        pendingSingleExportFile = file
        pendingSingleExportAsPc = asPc
        val intent = Intent(Intent.ACTION_CREATE_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = mimeType
            putExtra(Intent.EXTRA_TITLE, file.name)
        }
        if (!launchCreateDocument(intent, REQ_EXPORT_SINGLE_FILE)) {
            pendingSingleExportFile = null
            pendingSingleExportAsPc = false
        }
    }

    private fun runExportSingleFile(srcFile: File, destUri: Uri, asPc: Boolean) {
        if (activeJob?.isActive == true) return
        val appCtx = AppSettings.wrapThemeContext(applicationContext)
        showProgress(getString(R.string.save_progress_export_file))
        activeJob = startExportSingleFileOp(appCtx, currentTarget, srcFile, destUri, asPc)
    }

    private fun isValidUserSaveFileName(name: String): Boolean {
        if (name.isEmpty() || name.startsWith(".") || name == "." || name == "..") return false
        if (name.contains('/') || name.contains('\\') || name.contains('\u0000')) return false
        return true
    }

    private fun performDuplicateFileCopy(entry: SaveFileEntry, dst: File, newName: String) {
        ensureGameNotRunning(this) {
            setSaveActionsEnabled(false)
            scope.launch {
                val error = try {
                    withContext(Dispatchers.IO) {
                        val parent = dst.parentFile ?: throw IOException("Invalid target directory")
                        val tmp = File(parent, ".dup_${System.nanoTime()}.tmp")
                        try {
                            entry.file.copyTo(tmp, overwrite = true)
                            if (!tmp.renameTo(dst)) {
                                tmp.copyTo(dst, overwrite = true)
                                tmp.delete()
                            }
                        } finally {
                            tmp.delete()
                        }
                    }
                    null
                } catch (e: Exception) {
                    e
                }
                if (isFinishing || isDestroyed) return@launch
                if (error == null) {
                    refreshFileList()
                    Toast.makeText(
                        this@SaveManagerActivity,
                        getString(R.string.save_backup_created_toast, newName),
                        Toast.LENGTH_SHORT
                    ).show()
                } else {
                    setSaveActionsEnabled(true)
                    showMessageDialog(
                        getString(R.string.error),
                        error.localizedMessage ?: getString(R.string.error)
                    )
                }
            }
        }
    }

    private fun showDuplicateFileDialog(entry: SaveFileEntry) {
        val input = EditText(this).apply {
            inputType = InputType.TYPE_CLASS_TEXT
            setText("${entry.file.name}.bak")
        }
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_backup_title)
                .setView(UiKit.dialogContent(this, input))
                .setPositiveButton(R.string.ok) { _, _ ->
                    val newName = input.text.toString().trim()
                    if (!isValidUserSaveFileName(newName)) {
                        Toast.makeText(this, R.string.save_invalid_filename, Toast.LENGTH_SHORT).show()
                        return@setPositiveButton
                    }
                    val parent = entry.file.parentFile
                    if (parent == null) {
                        Toast.makeText(this, R.string.save_invalid_filename, Toast.LENGTH_SHORT).show()
                        return@setPositiveButton
                    }
                    val dst = File(parent, newName)
                    val sameFile = try {
                        dst.canonicalPath == entry.file.canonicalPath
                    } catch (_: IOException) {
                        dst.absolutePath == entry.file.absolutePath
                    }
                    if (sameFile) {
                        Toast.makeText(this, R.string.save_invalid_filename, Toast.LENGTH_SHORT).show()
                        return@setPositiveButton
                    }
                    if (dst.exists()) {
                        val confirmMsg = GamepadBridge.tr(
                            this,
                            "文件“$newName”已存在，是否覆盖？",
                            "「$newName」は既に存在します。上書きしますか？",
                            "\"$newName\" already exists. Overwrite?"
                        )
                        trackDialog(
                            AlertDialog.Builder(this)
                                .setTitle(R.string.save_backup_title)
                                .setMessage(confirmMsg)
                                .setPositiveButton(R.string.ok) { _, _ ->
                                    performDuplicateFileCopy(entry, dst, newName)
                                }
                                .setNegativeButton(R.string.cancel, null)
                                .show()
                        )
                    } else {
                        performDuplicateFileCopy(entry, dst, newName)
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun showRenameFileDialog(entry: SaveFileEntry) {
        val input = EditText(this).apply {
            inputType = InputType.TYPE_CLASS_TEXT
            setText(entry.file.name)
        }
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_rename_title)
                .setView(UiKit.dialogContent(this, input))
                .setPositiveButton(R.string.ok) { _, _ ->
                    val newName = input.text.toString().trim()
                    if (newName == entry.file.name) {
                        return@setPositiveButton
                    }
                    if (!isValidUserSaveFileName(newName)) {
                        Toast.makeText(this, R.string.save_invalid_filename, Toast.LENGTH_SHORT).show()
                        return@setPositiveButton
                    }
                    ensureGameNotRunning(this) {
                        val dst = File(entry.file.parentFile, newName)
                        if (dst.exists()) {
                            Toast.makeText(this, R.string.save_rename_exists_toast, Toast.LENGTH_SHORT).show()
                            return@ensureGameNotRunning
                        }
                        if (entry.file.renameTo(dst)) {
                            refreshFileList()
                            Toast.makeText(
                                this,
                                getString(R.string.save_renamed_toast, newName),
                                Toast.LENGTH_SHORT
                            ).show()
                        } else {
                            Toast.makeText(this, R.string.save_rename_failed_toast, Toast.LENGTH_SHORT).show()
                        }
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun showDeleteSingleFileDialog(entry: SaveFileEntry) {
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_delete_title)
                .setMessage(getString(R.string.save_delete_confirm_msg, entry.relativePath))
                .setPositiveButton(R.string.ok) { _, _ ->
                    ensureGameNotRunning(this) {
                        if (entry.file.delete()) {
                            refreshFileList()
                            Toast.makeText(
                                this,
                                getString(R.string.save_deleted_toast, entry.relativePath),
                                Toast.LENGTH_SHORT
                            ).show()
                        } else {
                            Toast.makeText(this, R.string.save_delete_failed_toast, Toast.LENGTH_SHORT).show()
                        }
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun showClearSavesDialog() {
        if (activeJob?.isActive == true) return
        if (currentEntries.isEmpty()) {
            Toast.makeText(this, R.string.save_clear_already_empty, Toast.LENGTH_SHORT).show()
            return
        }
        confirmDeleteAllSaves()
    }

    private fun confirmDeleteAllSaves() {
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(R.string.save_clear_confirm_title)
                .setMessage(getString(R.string.save_clear_confirm_msg, currentEntries.size))
                .setPositiveButton(R.string.ok) { _, _ ->
                    ensureGameNotRunning(this) {
                        runClearAllSaves()
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
        )
    }

    private fun runClearAllSaves() {
        if (activeJob?.isActive == true) return
        val target = currentTarget
        val appCtx = AppSettings.wrapThemeContext(applicationContext)
        showProgress(
            GamepadBridge.tr(
                this,
                "正在备份并清空存档…",
                "セーブデータをバックアップして消去中…",
                "Backing up and clearing saves…"
            )
        )
        activeJob = startClearSavesOp(appCtx, target.saveDir, target.dirName)
    }

    private fun showProgress(message: String) {
        opProgressMessage = message
        if (isFinishing || isDestroyed) return
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        if (progressDialog == null) {
            progressDialog = Dialog(this).apply {
                setTitle(R.string.action_save_manager)
                setCancelable(false)
                setContentView(R.layout.progress_dialog)
                // Save operations are short and cannot be moved to the background or cancelled.
                findViewById<View>(R.id.action_bar)?.visibility = View.GONE
                HighRefreshRate.apply(this)
                show()
                activeGameAccentColor()?.let { UiKit.tintProgressDialog(this, it) }
            }
        }
        progressDialog?.findViewById<TextView>(R.id.text)?.text = message
    }

    private fun dismissProgress() {
        window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        val dlg = progressDialog
        progressDialog = null
        if (dlg != null && !isDestroyed && dlg.isShowing) {
            try {
                dlg.dismiss()
            } catch (_: Throwable) {
            }
        }
    }

    private fun showMessageDialog(title: String, message: String) {
        if (isFinishing || isDestroyed) return
        trackDialog(
            AlertDialog.Builder(this)
                .setTitle(title)
                .setMessage(message)
                .setPositiveButton(R.string.ok, null)
                .show()
        )
    }
}
