package io.github.kichikuou.xsystem4

import android.app.Activity
import android.content.ComponentCallbacks2
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.media.MediaScannerConnection
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.provider.OpenableColumns
import android.util.Log
import android.util.LruCache
import android.widget.Toast
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.charset.Charset
import java.util.IdentityHashMap
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicLong

interface GameListObserver {
    fun onInstallProgress(path: String)
    fun onInstallSuccess()
    fun onInstallCancelled()
    fun onInstallFailure(msgId: Int)
}

sealed class InstallState {
    object Idle : InstallState()
    data class Installing(
        val progress: String?,
        val permille: Int? = null,
        val cancellable: Boolean = false,
        val resumable: Boolean = false
    ) : InstallState()
    object Succeeded : InstallState()
    data class Cancelled(val paused: Boolean = false) : InstallState()
    data class Failed(val msgId: Int) : InstallState()
}

data class Item @JvmOverloads constructor(
    val name: String,
    val path: File,
    val homedir: File,
    val savedir: File?,
    val icon: File?,
    val error: String?,
    val isLinked: Boolean = false
) {
    @Volatile
    internal var cachedClassifiedId: String? = null
    @Volatile
    internal var cachedEngine: GameEngine? = null
    @Volatile
    internal var cachedHasMod: Boolean? = null
    @Volatile
    internal var cachedModInfoResolved: Boolean = false
    @Volatile
    internal var cachedModInfo: InstalledModInfo? = null
    @Volatile
    internal var cachedIconFingerprint: String? = null
    @Volatile
    internal var cachedHasLocalCnMarkers: Boolean? = null
    @Volatile
    internal var cachedHasExplicitNonCnEdition: Boolean? = null

    internal fun iconFingerprint(): String {
        cachedIconFingerprint?.let { return it }
        val computed = icon?.takeIf { it.isFile }?.let { "${it.lastModified()}:${it.length()}" }.orEmpty()
        cachedIconFingerprint = computed
        return computed
    }

    internal fun invalidateMetadataCache() {
        cachedClassifiedId = null
        cachedEngine = null
        cachedHasMod = null
        cachedModInfoResolved = false
        cachedModInfo = null
        cachedIconFingerprint = null
        cachedHasLocalCnMarkers = null
        cachedHasExplicitNonCnEdition = null
        System4BootEntry.invalidateCache(path)
        invalidateIconBitmapCache(icon)
    }

    companion object {
        private val iconBitmapCache = object : LruCache<String, Bitmap>(8 * 1024) {
            override fun sizeOf(key: String, value: Bitmap): Int =
                runCatching { value.allocationByteCount / 1024 }
                    .getOrElse { (value.width * value.height * 4) / 1024 }
                    .coerceAtLeast(1)
        }

        internal fun invalidateIconBitmapCache(iconFile: File?) {
            val prefix = iconFile?.absolutePath ?: return
            runCatching {
                synchronized(iconBitmapCache) {
                    val keys = iconBitmapCache.snapshot().keys.filter { it.startsWith("$prefix:") }
                    for (k in keys) {
                        iconBitmapCache.remove(k)
                    }
                }
            }
        }

        fun clearIconBitmapCache() {
            synchronized(iconBitmapCache) {
                iconBitmapCache.evictAll()
            }
        }

        fun trimIconBitmapCache(level: Int) {
            when {
                level >= ComponentCallbacks2.TRIM_MEMORY_RUNNING_LOW -> {
                    clearIconBitmapCache()
                }
                level >= ComponentCallbacks2.TRIM_MEMORY_RUNNING_MODERATE -> {
                    synchronized(iconBitmapCache) {
                        iconBitmapCache.trimToSize(iconBitmapCache.maxSize() / 2)
                    }
                }
            }
        }

        internal fun iconBitmapCacheSizeKbForTest(): Int =
            synchronized(iconBitmapCache) { iconBitmapCache.size() }

        @JvmOverloads
        fun fromDirectory(dir: File, homedir: File, context: Context, isLinked: Boolean = false): Item =
            fromDirectory(dir, homedir, context, isLinked = isLinked, prelistedChildren = null)

        internal fun fromDirectory(
            dir: File,
            homedir: File,
            context: Context,
            isLinked: Boolean = false,
            prelistedChildren: Array<out File>?
        ): Item {
            val children = prelistedChildren ?: dir.listFiles().orEmpty()
            val files = children.filter { it.isFile }
            val fileNames = files.map { it.name }
            val isLegacySys3 = GameCatalog.isLegacySystem3GameFiles(fileNames)
            val isSys3x = isLegacySys3 || GameCatalog.isSystem3xGameFiles(fileNames)
            val resolvedEngine = when {
                isLegacySys3 -> GameEngine.SYSTEM13
                isSys3x -> GameEngine.SYSTEM35
                else -> GameEngine.SYSTEM4
            }
            val iniFile = resolveLaunchIniFile(dir, files)
            val iniExists = files.any { it.name == iniFile.name } ||
                (prelistedChildren == null && files.isEmpty() && iniFile.exists())
            if (!iniExists && !isSys3x) {
                val err = context.getString(R.string.toast_no_ini, dir.path)
                Log.w("GameList", err)
                return Item(dir.name, dir, homedir, null, null, err, isLinked = isLinked).apply {
                    cachedEngine = resolvedEngine
                    GameCatalog.classifyItem(this, children)
                    cachedHasMod = false
                    cachedModInfo = null
                    cachedModInfoResolved = true
                    cachedIconFingerprint = ""
                    cachedHasLocalCnMarkers = GameCatalog.hasLocalChineseMarkers(dir, children)
                    cachedHasExplicitNonCnEdition = GameCatalog.hasExplicitNonChineseEdition(dir, files)
                }
            }
            val rawIniBytes = if (iniExists) runCatching { iniFile.readBytes() }.getOrNull() else null
            val ini = if (rawIniBytes != null) System40Ini.parse(rawIniBytes) else System40Ini(null, null)
            val earlyClassifiedId = GameCatalog.classifyGameRootDir(dir, children)
            val isBuiltInEarly = earlyClassifiedId != null && GameCatalog.isBuiltInGameId(earlyClassifiedId)
            val fallbackSys3Name = if (isSys3x) {
                when {
                    isLegacySys3 -> GameCatalog.legacySystem3Title(dir, files) ?: dir.name
                    earlyClassifiedId == GameCatalog.ID_RANCE04 -> context.getString(R.string.game_rance04_title)
                    earlyClassifiedId == GameCatalog.ID_RANCE41 -> context.getString(R.string.game_rance41_title)
                    earlyClassifiedId == GameCatalog.ID_RANCE42 -> context.getString(R.string.game_rance42_title)
                    earlyClassifiedId == GameCatalog.ID_RANCE5D -> context.getString(R.string.game_rance5d_title)
                    earlyClassifiedId == GameCatalog.ID_ESCALAYER -> context.getString(R.string.game_escalayer_title)
                    earlyClassifiedId == GameCatalog.ID_KICHIKUOU -> context.getString(R.string.game_kichikuou_title)
                    earlyClassifiedId == GameCatalog.ID_DAIAKUJI -> context.getString(R.string.game_daiakuji_title)
                    earlyClassifiedId == GameCatalog.ID_TSUMAMIGUI -> context.getString(R.string.game_tsumamigui_title)
                    earlyClassifiedId == GameCatalog.ID_KAERUNYO -> context.getString(R.string.game_kaerunyo_title)
                    earlyClassifiedId == GameCatalog.ID_ATLACHNACHA -> context.getString(R.string.game_atlachnacha_title)
                    earlyClassifiedId == GameCatalog.ID_REISHIKI -> context.getString(R.string.game_reishiki_title)
                    else -> dir.name
                }
            } else {
                null
            }
            val fallbackSys4Name = if (!isSys3x && iniExists) {
                resolveFallbackSystem4Name(dir, ini, fileNames)
            } else {
                null
            }
            val effectiveGameName = ini.gameName?.takeIf { it.isNotBlank() } ?: fallbackSys3Name ?: fallbackSys4Name
            if (effectiveGameName == null) {
                val err = context.getString(R.string.toast_no_GameName, iniFile.path)
                Log.w("GameList", err)
                val icon = if (isBuiltInEarly) null else findIconFromFiles(dir, files, context, isLinked)
                val iconFp = icon?.takeIf { it.isFile }?.let { "${it.lastModified()}:${it.length()}" }.orEmpty()
                return Item(dir.name, dir, homedir, null, icon, err, isLinked = isLinked).apply {
                    cachedEngine = resolvedEngine
                    if (earlyClassifiedId != null) {
                        cachedClassifiedId = earlyClassifiedId
                    } else {
                        GameCatalog.classifyItem(this, children)
                    }
                    cachedHasMod = false
                    cachedModInfo = null
                    cachedModInfoResolved = true
                    cachedIconFingerprint = iconFp
                    cachedHasLocalCnMarkers = GameCatalog.hasLocalChineseMarkers(dir, children)
                    cachedHasExplicitNonCnEdition = GameCatalog.hasExplicitNonChineseEdition(dir, files, iniFile, ini)
                }
            }
            if (!isSys3x) {
                System4BootEntry.listEntries(dir, children)
            }
            val launchTarget = System4BootEntry.resolveLaunchTarget(context, dir, files)
            val savedir = resolveSaveDirForTarget(context, dir, launchTarget, files, iniFile, rawIniBytes)
            if (!savedir.isDirectory) {
                savedir.mkdirs()
            }
            val detectedMod = detectInstalledMod(dir, ini, files)
            val modDetectorPrimaryIni = files.firstOrNull { it.name == "System40.ini" }
                ?: files.firstOrNull { it.name == "AliceStart.ini" }
                ?: files.firstOrNull {
                    it.name.equals("System40.ini", ignoreCase = true) ||
                        it.name.equals("AliceStart.ini", ignoreCase = true)
                }
            val launchMatchesModDetectorIni = iniExists &&
                (modDetectorPrimaryIni == null || iniFile.name == modDetectorPrimaryIni.name)
            val modMeta = if (launchMatchesModDetectorIni) {
                InstalledModInfo.readOrInfer(dir, ini, files, knownHasMod = detectedMod)
            } else {
                InstalledModInfo.readOrInfer(dir, parsedIni = null, prelistedFiles = files, knownHasMod = null)
            }
            val hasModMarker = modMeta != null || detectedMod
            val rawName = effectiveGameName.replace("兰斯１０", "兰斯10")
            val displayName = if (hasModMarker) {
                val bakIni = files.firstOrNull { it.name == "AliceStart.ini.vanilla.bak" }
                    ?: files.firstOrNull { it.name == "System40.ini.vanilla.bak" }
                val baseName = (bakIni?.let { System40Ini.parse(it).gameName }
                    ?: when {
                        rawName.contains("收费必是倒卖") || rawName.contains("日不落") ||
                            rawName.contains("全系列") || rawName.contains("bfyy", ignoreCase = true) ->
                            "兰斯10 决战"
                        rawName.contains("大战国") || rawName.contains("大戦国") ||
                            rawName.contains("daisengoku", ignoreCase = true) ->
                            "战国兰斯"
                        else -> rawName
                    })
                    .replace("兰斯１０", "兰斯10")
                    .removeSuffix("[MOD]")
                    .trim()
                val verLabel = modMeta?.version?.takeIf { it.isNotBlank() }
                val groupLabel = modMeta?.group?.takeIf { it.isNotBlank() }
                val tag = if (modMeta?.kind == InstalledModInfo.KIND_CN_PATCH) "汉化" else "MOD"
                when {
                    modMeta?.kind != InstalledModInfo.KIND_CN_PATCH &&
                        groupLabel != null &&
                        verLabel != null &&
                        !groupLabel.equals(verLabel, ignoreCase = true) ->
                        "$baseName [$tag · $groupLabel · $verLabel]"
                    verLabel != null ->
                        "$baseName [$tag · $verLabel]"
                    else ->
                        "$baseName [$tag]"
                }
            } else {
                rawName
            }
            val probeItem = Item(displayName, dir, homedir, savedir, null, null, isLinked = isLinked).apply {
                cachedEngine = resolvedEngine
                if (earlyClassifiedId != null) {
                    cachedClassifiedId = earlyClassifiedId
                }
            }
            val finalClassifiedId = earlyClassifiedId ?: GameCatalog.classifyItem(probeItem, children)
            val icon = if (GameCatalog.isBuiltInGameId(finalClassifiedId)) {
                null
            } else {
                findIconFromFiles(dir, files, context, isLinked)
            }
            val iconFp = icon?.takeIf { it.isFile }?.let { "${it.lastModified()}:${it.length()}" }.orEmpty()
            val finalItem = if (icon == null) probeItem else probeItem.copy(icon = icon)
            return finalItem.apply {
                cachedEngine = resolvedEngine
                if (probeItem.cachedClassifiedId != null) {
                    cachedClassifiedId = probeItem.cachedClassifiedId
                }
                cachedHasMod = hasModMarker
                cachedModInfo = modMeta
                cachedModInfoResolved = true
                cachedIconFingerprint = iconFp
                cachedHasLocalCnMarkers = GameCatalog.hasLocalChineseMarkers(dir, children)
                cachedHasExplicitNonCnEdition = GameCatalog.hasExplicitNonChineseEdition(dir, files, iniFile, ini)
            }
        }

        @JvmOverloads
        fun resolveFallbackSystem4Name(dir: File, ini: System40Ini, prelistedFileNames: List<String>? = null): String? {
            val fileNames = prelistedFileNames ?: dir.listFiles()?.filter { it.isFile }?.map { it.name }.orEmpty()
            val matchedCodeFile = GameCatalog.matchConfiguredSystem4CodeFileName(ini.codeName, fileNames)
                ?: ini.codeName?.let { System4BootEntry.resolveConfiguredScript(it, dir)?.name }
                ?: return null
            val repaired = ArchiveExtractor.repairSjisAsGbkMojibake(matchedCodeFile)
            return repaired.substringBeforeLast('.').takeIf { it.isNotBlank() }
                ?: repaired.takeIf { it.isNotBlank() }
                ?: dir.name.takeIf { it.isNotBlank() }
        }

        const val NON_VANILLA_BASELINE_MARKER = ".mod_non_vanilla_baseline"
        const val DAISENGOKU_SAVE_DIR_SUFFIX = "__SaveDataDSR"

        fun resolveSaveDir(filesDir: File, gameDir: File, parsedIni: System40Ini? = null): File {
            val ini = parsedIni ?: run {
                val iniFile = File(gameDir, "System40.ini").takeIf { it.isFile }
                    ?: File(gameDir, "AliceStart.ini").takeIf { it.isFile }
                iniFile?.let { System40Ini.parse(it) }
            }
            val suffix = if (ini?.SaveFolder?.equals("SaveDataDSR", ignoreCase = true) == true) {
                DAISENGOKU_SAVE_DIR_SUFFIX
            } else {
                ""
            }
            return File(filesDir, "saves/${gameDir.name}$suffix")
        }

        private fun saveDirName(
            context: Context,
            gameDir: File,
            target: File,
            prelistedFiles: List<File>? = null,
            preReadIniFile: File? = null,
            preReadIniBytes: ByteArray? = null
        ): String {
            val base = LinkedGameStorage.resolveSaveDirBaseName(context, gameDir)
            val suffix = if (System4BootEntry.usesDaiSengokuSaveFolder(
                    gameDir,
                    target,
                    prelistedFiles,
                    preReadIniFile,
                    preReadIniBytes
                )
            ) {
                DAISENGOKU_SAVE_DIR_SUFFIX
            } else {
                ""
            }
            return "$base$suffix"
        }

        fun resolveSaveDirForTarget(context: Context, gameDir: File, target: File): File =
            AppStorage.saveDir(context, saveDirName(context, gameDir, target))

        internal fun resolveSaveDirForTarget(
            context: Context,
            gameDir: File,
            target: File,
            prelistedFiles: List<File>?,
            preReadIniFile: File?,
            preReadIniBytes: ByteArray?
        ): File = AppStorage.saveDir(
            context,
            saveDirName(context, gameDir, target, prelistedFiles, preReadIniFile, preReadIniBytes)
        )

        fun resolveSaveDir(context: Context, gameDir: File): File =
            resolveSaveDirForTarget(context, gameDir, System4BootEntry.resolveLaunchTarget(context, gameDir))

        @JvmOverloads
        fun detectInstalledMod(
            dir: File,
            parsedIni: System40Ini? = null,
            prelistedFiles: List<File>? = null
        ): Boolean {
            val children = prelistedFiles ?: dir.listFiles()?.filter { it.isFile }
            if (children != null) {
                for (f in children) {
                    if (!f.isFile) continue
                    val name = f.name
                    if (name == InstalledModInfo.META_FILE_NAME ||
                        name == ".mod_installed_files.txt" ||
                        name == NON_VANILLA_BASELINE_MARKER
                    ) {
                        return true
                    }
                    val lower = name.lowercase()
                    if (lower.endsWith(".vanilla.bak") ||
                        (lower.startsWith("rance10modcg") && lower.endsWith(".afa")) ||
                        (lower.startsWith("rance10modflat") && lower.endsWith(".afa")) ||
                        lower == "rance10amsicons.afa" ||
                        (lower.startsWith("rance10cgbfyy") && lower.endsWith(".afa")) ||
                        (lower.startsWith("rance10flatbfyy") && lower.endsWith(".afa")) ||
                        lower == "daisengoku.ain" ||
                        lower == "daisengokugm.ald" ||
                        lower == "daisengokubm.ald" ||
                        lower == "rance7gm.ald" ||
                        lower == "alicecngm.ald" ||
                        (lower.endsWith("gm.ald") && (lower.contains("愴崙") || lower.contains("戦国") || lower.contains("战国") || lower.contains("sengoku"))) ||
                        lower == "asratest.ini" ||
                        lower == "作弊码.txt" ||
                        (lower == "rance10.ain" && f.length() > 12_000_000L)
                    ) {
                        return true
                    }
                }
            } else if (File(dir, InstalledModInfo.META_FILE_NAME).isFile ||
                File(dir, ".mod_installed_files.txt").isFile ||
                File(dir, NON_VANILLA_BASELINE_MARKER).isFile
            ) {
                return true
            }
            val ini = parsedIni ?: run {
                val iniFile = children?.firstOrNull { it.name == "System40.ini" }
                    ?: children?.firstOrNull { it.name == "AliceStart.ini" }
                    ?: children?.firstOrNull {
                        it.name.equals("System40.ini", ignoreCase = true) ||
                            it.name.equals("AliceStart.ini", ignoreCase = true)
                    }
                    ?: File(dir, "System40.ini").takeIf { it.isFile }
                    ?: File(dir, "AliceStart.ini").takeIf { it.isFile }
                iniFile?.let { System40Ini.parse(it) }
            }
            if (ini != null) {
                if (ini.SaveFolder?.equals("ModSaveData", ignoreCase = true) == true ||
                    ini.SaveFolder?.equals("SaveDataBFYY", ignoreCase = true) == true ||
                    ini.SaveFolder?.equals("SaveDataDSR", ignoreCase = true) == true
                ) {
                    return true
                }
                val gn = ini.gameName ?: ""
                if (gn.contains("收费必是倒卖") || gn.contains("日不落") ||
                    gn.contains("全系列") || gn.contains("bfyy", ignoreCase = true) ||
                    gn.contains("大战国") || gn.contains("大戦国") ||
                    gn.contains("daisengoku", ignoreCase = true) ||
                    gn.contains("[MOD")
                ) {
                    return true
                }
            }
            return false
        }

        private fun isSymbolicLinkSafe(file: File): Boolean =
            runCatching { java.nio.file.Files.isSymbolicLink(file.toPath()) }.getOrDefault(false)

        fun canRestoreVanillaDir(dir: File): Boolean {
            if (!dir.isDirectory) return false
            val topChildren = dir.listFiles() ?: return false
            var hasJournal = false
            var hasModMeta = false
            var hasTopBackup = false
            val subdirs = ArrayList<File>()
            for (child in topChildren) {
                val name = child.name
                if (child.isFile) {
                    if (name == NON_VANILLA_BASELINE_MARKER) {
                        return false
                    }
                    if (name == ".mod_installed_files.txt") {
                        hasJournal = true
                    } else if (name == InstalledModInfo.META_FILE_NAME) {
                        hasModMeta = true
                    } else if (name.endsWith(".vanilla.bak")) {
                        hasTopBackup = true
                    }
                } else if (child.isDirectory && !isIgnoredModDir(child) && !isSymbolicLinkSafe(child)) {
                    subdirs.add(child)
                }
            }
            if (hasJournal || hasTopBackup) {
                return true
            }
            if (subdirs.isEmpty()) {
                return false
            }
            val nestedDirs = if (hasModMeta) ArrayList<File>() else null
            for (sub in subdirs) {
                val children = sub.listFiles() ?: continue
                for (entry in children) {
                    if (entry.isFile && entry.name.endsWith(".vanilla.bak")) {
                        return true
                    }
                    if (nestedDirs != null &&
                        entry.isDirectory &&
                        !isIgnoredModDir(entry) &&
                        !isSymbolicLinkSafe(entry)
                    ) {
                        nestedDirs.add(entry)
                    }
                }
            }
            if (nestedDirs.isNullOrEmpty()) {
                return false
            }
            return nestedDirs.any { nested ->
                nested.walkTopDown()
                    .maxDepth(2)
                    .onEnter { d -> d == nested || (!isIgnoredModDir(d) && !isSymbolicLinkSafe(d)) }
                    .any { it.isFile && it.name.endsWith(".vanilla.bak") }
            }
        }

        private fun findIconFromFiles(dir: File, files: List<File>, context: Context, isLinked: Boolean): File? {
            files.firstOrNull { it.isFile && it.extension.equals("ico", ignoreCase = true) }?.let { return it }
            if (isLinked || !dir.canWrite()) {
                return LinkedGameStorage.findOrExtractIconReadOnly(context, dir, files)
            }
            val exeFiles = files.filter { file ->
                file.isFile && file.extension.equals("exe", ignoreCase = true) &&
                    !file.name.equals("OpenSaveFolder.exe", ignoreCase = true) &&
                    !file.name.equals("ResetConfig.exe", ignoreCase = true) &&
                    !file.name.equals("Uninstaller.exe", ignoreCase = true)
            }
            if (exeFiles.isEmpty()) return null
            val cacheDir = File(context.applicationContext.cacheDir, "linked_icons")
            val noIconMarker = File(cacheDir, "${LinkedGameStorage.shortPathHash(LinkedGameStorage.normalizePath(dir))}.noicon")
            val newestExeMtime = exeFiles.maxOf { it.lastModified() }
            if (noIconMarker.isFile && noIconMarker.lastModified() >= newestExeMtime) {
                return null
            }
            try {
                exeFiles.forEach { exeFile ->
                    PEResourceExtractor.create(exeFile)?.extractIcon()?.let { bytes ->
                        return try {
                            val f = File(dir, ".xsystem4.ico")
                            val tmp = File(dir, ".xsystem4.ico.tmp")
                            tmp.writeBytes(bytes)
                            if (!tmp.renameTo(f)) {
                                f.writeBytes(bytes)
                                tmp.delete()
                            }
                            if (noIconMarker.exists()) {
                                noIconMarker.delete()
                            }
                            f
                        } catch (_: Throwable) {
                            LinkedGameStorage.findOrExtractIconReadOnly(context, dir, files)
                        }
                    }
                }
                if (cacheDir.isDirectory || cacheDir.mkdirs()) {
                    noIconMarker.writeBytes(ByteArray(0))
                    noIconMarker.setLastModified(maxOf(System.currentTimeMillis(), newestExeMtime))
                }
            } catch (e: Throwable) {
                Log.e("GameList", "Failed to extract or write icon", e)
            }
            return null
        }
    }

    internal fun getCachedIconBitmap(reqSize: Int): Bitmap? {
        val iconFile = icon ?: return null
        val fp = cachedIconFingerprint?.takeIf { it.isNotEmpty() } ?: return null
        val clampedSize = UiKit.normalizeBuiltInIconTargetPx(reqSize)
        val cacheKey = "${iconFile.absolutePath}:$fp:$clampedSize"
        return runCatching {
            synchronized(iconBitmapCache) {
                iconBitmapCache.get(cacheKey)?.takeIf { !it.isRecycled }
            }
        }.getOrNull()
    }

    fun getIconBitmap(reqSize: Int): Bitmap? {
        return try {
            val iconFile = icon ?: return null
            val clampedSize = UiKit.normalizeBuiltInIconTargetPx(reqSize)
            getCachedIconBitmap(clampedSize)?.let { return it }
            if (!iconFile.isFile) return null
            val fp = "${iconFile.lastModified()}:${iconFile.length()}"
            cachedIconFingerprint = fp
            val cacheKey = "${iconFile.absolutePath}:$fp:$clampedSize"
            synchronized(iconBitmapCache) {
                iconBitmapCache.get(cacheKey)?.takeIf { !it.isRecycled }
            }?.let { return it }

            val bytes = iconFile.readBytes()
            if (bytes.size < 6) return null
            val isPngHeader = bytes.size >= 8 &&
                bytes[0] == 0x89.toByte() &&
                bytes[1] == 0x50.toByte() &&
                bytes[2] == 0x4E.toByte() &&
                bytes[3] == 0x47.toByte()
            if (!isPngHeader) {
                val buf = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
                val reserved = buf.short.toInt() and 0xFFFF
                val icoType = buf.short.toInt() and 0xFFFF
                val count = buf.short.toInt() and 0xFFFF
                if (reserved != 0 || (icoType != 1 && icoType != 2) || count <= 0) {
                    return null
                }
                if (6L + count.toLong() * 16L > bytes.size.toLong()) {
                    return null
                }
                val validEntries = ArrayList<ByteArray>(count)
                for (idx in 0 until count) {
                    val entryBytes = ByteArray(16)
                    buf.get(entryBytes)
                    val entryBuf = ByteBuffer.wrap(entryBytes).order(ByteOrder.LITTLE_ENDIAN)
                    val planes = entryBuf.getShort(4).toInt() and 0xFFFF
                    val bitCount = entryBuf.getShort(6).toInt() and 0xFFFF
                    val size = entryBuf.getInt(8)
                    val offset = entryBuf.getInt(12)
                    if (offset >= 0 && size > 0 && offset.toLong() + size.toLong() <= bytes.size.toLong() &&
                        planes >= 0 && bitCount >= 0
                    ) {
                        validEntries.add(entryBytes)
                    }
                }
                if (validEntries.isEmpty()) {
                    return null
                }
                if (count > 1) {
                    val bestMatchEntry = validEntries.minWith(compareBy({
                        val rawW = it[0].toInt() and 0xFF
                        val width = if (rawW == 0) 256 else rawW
                        kotlin.math.abs(width - clampedSize)
                    }, {
                        val entryBuf = ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN)
                        val planes = entryBuf.getShort(4).toInt() and 0xFFFF
                        val bitCount = entryBuf.getShort(6).toInt() and 0xFFFF
                        -(bitCount * 16 + planes.coerceAtMost(15))
                    }))
                    buf.position(4)
                    buf.putShort(1)
                    buf.put(bestMatchEntry)
                }
            }

            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
            val decodeOpts = BitmapFactory.Options().apply {
                inSampleSize = UiKit.computeIconSampleSize(bounds.outWidth, bounds.outHeight, clampedSize)
                inPreferredConfig = Bitmap.Config.RGB_565
            }
            val decoded = BitmapFactory.decodeByteArray(bytes, 0, bytes.size, decodeOpts) ?: return null
            val maxDim = maxOf(decoded.width, decoded.height)
            val scaled = if (maxDim > clampedSize && decoded.width > 0 && decoded.height > 0) {
                val scale = clampedSize.toFloat() / maxDim.toFloat()
                val outW = kotlin.math.round(decoded.width * scale).toInt().coerceAtLeast(1)
                val outH = kotlin.math.round(decoded.height * scale).toInt().coerceAtLeast(1)
                val resized = Bitmap.createScaledBitmap(decoded, outW, outH, true)
                if (resized !== decoded) decoded.recycle()
                resized
            } else {
                decoded
            }
            val finalBitmap = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                val hw = runCatching { scaled.copy(Bitmap.Config.HARDWARE, false) }.getOrNull()
                if (hw != null) {
                    if (hw !== scaled) scaled.recycle()
                    hw
                } else {
                    scaled
                }
            } else {
                scaled
            }
            synchronized(iconBitmapCache) {
                iconBitmapCache.put(cacheKey, finalBitmap)
            }
            finalBitmap
        } catch (_: Throwable) {
            null
        }
    }
}

data class System40Ini(val gameName: String?, val SaveFolder: String?, val codeName: String? = null) {
    companion object {
        private val ASSIGNMENT_REGEX =
            Regex("""^([A-Za-z][A-Za-z0-9_-]*)\s*=\s*(?:"([^"\r\n]*)"|([^\s;#/\r\n][^\r\n]*?))\s*(?:(?:;|//).*)?$""")

        private fun hasUtf8Bom(raw: ByteArray): Boolean =
            raw.size >= 3 &&
                raw[0] == 0xEF.toByte() &&
                raw[1] == 0xBB.toByte() &&
                raw[2] == 0xBF.toByte()

        // Matches native xsystem4 sys4_bytes_look_utf8: strict UTF-8 across the whole file,
        // accepting a UTF-8 BOM, any 3-/4-byte UTF-8 sequence, or genuine 2-byte-only UTF-8
        // (European accented Latin / Cyrillic / Greek) without misidentifying single-char GB2312 coincidences.
        private fun bytesLookUtf8(raw: ByteArray): Boolean {
            if (hasUtf8Bom(raw)) return true
            var hasThreeOrFourByte = false
            var twoByteCount = 0
            var asciiLetterCount = 0
            var twoByteCyrillicOrGreek = 0
            var twoByteLatinAccented = 0
            var i = 0
            while (i < raw.size) {
                val b0 = raw[i].toInt() and 0xFF
                when {
                    b0 < 0x80 -> {
                        if (b0 in 'A'.code..'Z'.code || b0 in 'a'.code..'z'.code) {
                            asciiLetterCount++
                        }
                        i++
                    }
                    b0 in 0xC2..0xDF -> {
                        if (i + 1 >= raw.size) return false
                        val b1 = raw[i + 1].toInt() and 0xFF
                        if ((b1 and 0xC0) != 0x80) return false
                        val cp = ((b0 and 0x1F) shl 6) or (b1 and 0x3F)
                        twoByteCount++
                        if (cp in 0x00C0..0x024F) {
                            twoByteLatinAccented++
                        } else if (cp in 0x0370..0x052F) {
                            twoByteCyrillicOrGreek++
                        }
                        i += 2
                    }
                    b0 in 0xE0..0xEF -> {
                        if (i + 2 >= raw.size) return false
                        val b1 = raw[i + 1].toInt() and 0xFF
                        val b2 = raw[i + 2].toInt() and 0xFF
                        if ((b1 and 0xC0) != 0x80 || (b2 and 0xC0) != 0x80) return false
                        if (b0 == 0xE0 && b1 < 0xA0) return false
                        if (b0 == 0xED && b1 >= 0xA0) return false
                        hasThreeOrFourByte = true
                        i += 3
                    }
                    b0 in 0xF0..0xF4 -> {
                        if (i + 3 >= raw.size) return false
                        val b1 = raw[i + 1].toInt() and 0xFF
                        val b2 = raw[i + 2].toInt() and 0xFF
                        val b3 = raw[i + 3].toInt() and 0xFF
                        if ((b1 and 0xC0) != 0x80 || (b2 and 0xC0) != 0x80 || (b3 and 0xC0) != 0x80) return false
                        if (b0 == 0xF0 && b1 < 0x90) return false
                        if (b0 == 0xF4 && b1 > 0x8F) return false
                        hasThreeOrFourByte = true
                        i += 4
                    }
                    else -> return false
                }
            }
            if (hasThreeOrFourByte) return true
            if (twoByteCount == 0) return false
            if (twoByteCyrillicOrGreek >= 2) return true
            if (twoByteLatinAccented >= 1 && (twoByteLatinAccented >= 2 || asciiLetterCount >= 2)) return true
            return twoByteCount >= 2 && asciiLetterCount >= 4
        }

        private val SJIS_CHARSET: Charset = Charset.forName("Shift_JIS")
        private val GBK_CHARSET: Charset = Charset.forName("GBK")
        private val CP1252_CHARSET: Charset? = runCatching { Charset.forName("windows-1252") }.getOrNull()
        private val parseCacheLocal = ThreadLocal<IdentityHashMap<ByteArray, System40Ini>?>()

        internal inline fun <T> withParseCache(block: () -> T): T {
            val prev = parseCacheLocal.get()
            if (prev != null) return block()
            parseCacheLocal.set(IdentityHashMap())
            return try {
                block()
            } finally {
                parseCacheLocal.remove()
            }
        }

        private fun detectLegacyCharset(sampleRaw: ByteArray): Charset {
            if (ArchiveExtractor.looksLikeCp1252(sampleRaw)) {
                return CP1252_CHARSET ?: Charsets.ISO_8859_1
            }
            val decoded = ArchiveExtractor.decodeBestCjkText(sampleRaw, preferGbkOnTie = true)
            return if (decoded == String(sampleRaw, SJIS_CHARSET) && decoded != String(sampleRaw, GBK_CHARSET)) {
                SJIS_CHARSET
            } else {
                GBK_CHARSET
            }
        }

        fun parse(file: File): System40Ini = parse(file.readBytes())

        fun parse(raw: ByteArray): System40Ini {
            val cache = parseCacheLocal.get()
            cache?.get(raw)?.let { return it }
            val body = if (hasUtf8Bom(raw)) raw.copyOfRange(3, raw.size) else raw
            val chosenCharset = if (bytesLookUtf8(raw)) {
                Charsets.UTF_8
            } else {
                val latin = String(body, Charsets.ISO_8859_1)
                var titleSample: ByteArray? = null
                var otherSample: ByteArray? = null
                for (line in latin.lines()) {
                    val m = ASSIGNMENT_REGEX.matchEntire(line.trim()) ?: continue
                    val rawValStr = m.groupValues[2].ifEmpty { m.groupValues[3] }
                    val rawVal = rawValStr.toByteArray(Charsets.ISO_8859_1)
                    if (rawVal.none { (it.toInt() and 0x80) != 0 }) continue
                    when (m.groupValues[1].lowercase(Locale.ROOT)) {
                        "gamename", "regist" -> if (titleSample == null) titleSample = rawVal
                        "codename", "savefolder" -> if (otherSample == null) otherSample = rawVal
                    }
                }
                val sample = titleSample ?: otherSample
                if (sample != null) detectLegacyCharset(sample) else GBK_CHARSET
            }
            val cp1252 = CP1252_CHARSET
            var gameName: String? = null
            var registName: String? = null
            var SaveFolder: String? = null
            var codeName: String? = null
            for (line in String(body, chosenCharset).lines()) {
                ASSIGNMENT_REGEX.matchEntire(line.trim())?.let {
                    val rawValue = it.groupValues[2].ifEmpty { it.groupValues[3] }
                    val value = if (chosenCharset == Charsets.UTF_8 || chosenCharset == cp1252) {
                        rawValue
                    } else {
                        ArchiveExtractor.repairSjisAsGbkMojibake(rawValue)
                    }
                    when (it.groupValues[1].lowercase(Locale.ROOT)) {
                        "gamename" -> gameName = value
                        "regist" -> registName = value
                        "savefolder" -> SaveFolder = value
                        "codename" -> codeName = value.trim()
                    }
                }
            }
            return System40Ini(gameName ?: registName, SaveFolder, codeName).also {
                cache?.put(raw, it)
            }
        }
    }
}

// Game directories whose deletion is still running (absolute paths). Process-wide and thread-safe,
// so concurrent GameList rescans exclude paths currently being uninstalled.
private val uninstallingPaths: MutableSet<String> = ConcurrentHashMap.newKeySet()
private val backgroundCleanupScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)

class GameList internal constructor(activity: Activity, initialScanAsync: Boolean) {
    constructor(activity: Activity) : this(activity, initialScanAsync = false)

    private val appContext: Context = activity.applicationContext
    internal val appFilesDir: File = appContext.filesDir
    internal val publicStorageRoot = AppStorage.publicRoot(appContext)
    @Volatile
    internal var isClosed: Boolean = false
        private set
    @Volatile
    internal var scannedLinkedStateGen: Long = LinkedGameStorage.stateGeneration()
        private set
    private val context: Context
        get() = AppSettings.wrapThemeContext(appContext)
    private val items: ArrayList<Item> = arrayListOf()
    @Volatile
    private var itemsSnapshot: List<Item> = emptyList()

    internal fun snapshotItems(): List<Item> = itemsSnapshot
    private val storageDirs: ArrayList<File> = arrayListOf()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private var installJob: Job? = null
    private var syncJob: Job? = null
    private val syncChangeCallbacks = ArrayList<() -> Unit>()
    private var retiringBarrierJob: Job? = null
    private var activeSessionGen: Long = 0L
    @Volatile
    private var activeAbortHandle: InstallAbortHandle? = null
    private var activeEvictPartial: (() -> List<File>)? = null
    private var diskSnapshot: Map<String, DirSignature> = emptyMap()
    @Volatile
    internal var hasCompletedInitialDiskScan: Boolean = !initialScanAsync
        private set
    private var needsInitialMaintenance: Boolean = initialScanAsync
    private var cachePersistedForCurrentVersion: Boolean = false
    @Volatile
    var dataVersion: Long = 1L
        private set
    operator fun get(index: Int): Item = items[index]
    val size: Int get() = items.size

    internal data class DirSignature(
        val dirModified: Long,
        val launchIniName: String,
        val launchIniModified: Long,
        val launchIniLength: Long,
        val modVersionIniName: String,
        val modVersionIniModified: Long,
        val modVersionIniLength: Long,
        val system3IniName: String,
        val system3IniModified: Long,
        val system3IniLength: Long,
        val extraMetadataFingerprints: List<String>,
        val iconName: String,
        val iconModified: Long,
        val iconLength: Long,
        val modMetaModified: Long,
        val modMetaLength: Long,
        val journalModified: Long,
        val journalLength: Long,
        val saveDirModified: Long,
        val saveDirEntries: List<String>,
        val selectedBootEntry: String = ""
    )

    companion object {
        private const val STARTUP_CACHE_FILE = ".gamelist_cache_v1.json"
        private const val STARTUP_CACHE_SCHEMA_VERSION = 1
        private val cacheFileLock = Any()
        private val cacheGeneration = AtomicLong(0L)
        private val cacheWriteExecutor = Executors.newSingleThreadExecutor { runnable ->
            Thread(runnable, "AliceHub gamelist cache").apply { isDaemon = true }
        }

        private fun currentCacheAppVersion(): String =
            "${BuildConfig.VERSION_CODE}:${BuildConfig.GIT_COMMIT}"

        internal fun clearStartupCache(context: Context) {
            cacheGeneration.incrementAndGet()
            val appCtx = context.applicationContext ?: context
            synchronized(cacheFileLock) {
                runCatching { File(appCtx.filesDir, STARTUP_CACHE_FILE).delete() }
                runCatching { File(appCtx.filesDir, "$STARTUP_CACHE_FILE.tmp").delete() }
            }
        }

        fun clearIconCaches() {
            Item.clearIconBitmapCache()
        }

        fun trimMemory(level: Int) {
            Item.trimIconBitmapCache(level)
        }

        internal fun computeDirSignature(dir: File, saveDir: File? = null): DirSignature =
            computeDirSignature(dir, saveDir, selectedBootEntry = "", prelistedChildren = null)

        internal fun computeDirSignature(
            dir: File,
            saveDir: File?,
            selectedBootEntry: String,
            prelistedChildren: Array<out File>?
        ): DirSignature {
            val children = prelistedChildren ?: dir.listFiles().orEmpty()
            val files = children.filter { it.isFile }
            val launchIni = resolveLaunchIniFile(dir, files).takeIf { f ->
                files.any { it.name == f.name } || f.isFile
            }
            val modVersionIni = OnlineInstaller.resolveModVersionIniFile(dir, files)
            val sys3Ini = files.firstOrNull { it.name == "System3.ini" }
                ?: files.firstOrNull { it.name.equals("system3.ini", ignoreCase = true) }
            val extraMeta = files.mapNotNull { f ->
                val lower = f.name.lowercase()
                if (lower.endsWith(".ini") ||
                    lower.endsWith(".chs") ||
                    lower.endsWith(".vanilla.bak") ||
                    lower == "rance10.ain"
                ) {
                    "${f.name}:${f.lastModified()}:${f.length()}"
                } else {
                    null
                }
            }.sorted()
            val iconFile = files.firstOrNull { it.extension.equals("ico", ignoreCase = true) }
            val modMeta = files.firstOrNull { it.name == InstalledModInfo.META_FILE_NAME }
            val journal = files.firstOrNull { it.name == ".mod_installed_files.txt" }
            val saveDirExists = saveDir != null && saveDir.isDirectory
            val saveEntries = if (saveDirExists) {
                saveDir!!.listFiles()?.map { entry ->
                    if (entry.isDirectory) "D:${entry.name}" else "F:${entry.name}"
                }?.sorted().orEmpty()
            } else {
                emptyList()
            }
            return DirSignature(
                dirModified = dir.lastModified(),
                launchIniName = launchIni?.name.orEmpty(),
                launchIniModified = launchIni?.lastModified() ?: 0L,
                launchIniLength = launchIni?.length() ?: 0L,
                modVersionIniName = modVersionIni?.name.orEmpty(),
                modVersionIniModified = modVersionIni?.lastModified() ?: 0L,
                modVersionIniLength = modVersionIni?.length() ?: 0L,
                system3IniName = sys3Ini?.name.orEmpty(),
                system3IniModified = sys3Ini?.lastModified() ?: 0L,
                system3IniLength = sys3Ini?.length() ?: 0L,
                extraMetadataFingerprints = extraMeta,
                iconName = iconFile?.name.orEmpty(),
                iconModified = iconFile?.lastModified() ?: 0L,
                iconLength = iconFile?.length() ?: 0L,
                modMetaModified = modMeta?.lastModified() ?: 0L,
                modMetaLength = modMeta?.length() ?: 0L,
                journalModified = journal?.lastModified() ?: 0L,
                journalLength = journal?.length() ?: 0L,
                saveDirModified = if (saveDirExists) saveDir!!.lastModified() else 0L,
                saveDirEntries = saveEntries,
                selectedBootEntry = selectedBootEntry
            )
        }
    }

    private fun discoverMountedStorageDirs(
        knownRoots: Set<String> = emptySet(),
        createDummyIfEmpty: Boolean = false
    ): List<Pair<File, Boolean>> {
        val result = ArrayList<Pair<File, Boolean>>()
        val publicRoot = AppStorage.publicRoot(appContext)
        AppStorage.ensureNoMediaForPublicStorage(appContext)
        AppStorage.backfillNoMediaIfNeeded(appContext)
        for (storagePath in AppStorage.gameRoots(appContext)) {
            val state = Environment.getExternalStorageState(storagePath)
            val writable = state != Environment.MEDIA_MOUNTED_READ_ONLY
            result.add(storagePath to writable)
            if (writable && storagePath.absolutePath !in knownRoots) {
                OnlineInstaller.recoverInterruptedReinstalls(storagePath)
            }
            if (createDummyIfEmpty && writable && storagePath.parentFile != publicRoot &&
                storagePath.parentFile != appContext.filesDir
            ) {
                val files = storagePath.listFiles()
                if (files != null && files.isEmpty()) {
                    val dummyFile = File(storagePath, "dummy.txt")
                    dummyFile.writeText("Create a subfolder here that stores game files.")
                    MediaScannerConnection.scanFile(
                        appContext,
                        arrayOf(dummyFile.absolutePath),
                        null,
                        null
                    )
                }
            }
        }
        return result
    }

    private fun bumpDataVersion() {
        itemsSnapshot = items.toList()
        dataVersion++
        scheduleStartupCachePersist()
    }

    private fun ensureStorageDirs(): List<File> {
        if (storageDirs.isEmpty()) {
            storageDirs.addAll(AppStorage.gameRoots(appContext))
        }
        return storageDirs
    }

    private fun primaryStorageDir(): File = ensureStorageDirs()[0]

    private fun isDetectedGameDirectoryFromChildren(dir: File, children: Array<out File>): Boolean =
        AppStorage.isDetectedGameDirectory(dir, children)

    private fun loadStartupCache() {
        val cacheFile = File(appContext.filesDir, STARTUP_CACHE_FILE)
        val raw = synchronized(cacheFileLock) {
            if (!cacheFile.isFile) return
            runCatching { cacheFile.readText(Charsets.UTF_8) }.getOrNull()
        } ?: return
        try {
            val root = JSONObject(raw)
            if (root.optInt("schemaVersion", -1) != STARTUP_CACHE_SCHEMA_VERSION) return
            val expectedPublicRoot = publicStorageRoot?.absolutePath.orEmpty()
            if (root.optString("publicRoot", "") != expectedPublicRoot) return
            val expectedLocale = AppSettings.resolveLocale(appContext).toLanguageTag()
            if (root.optString("localeTag", "") != expectedLocale) return

            val cachedRootsArr = root.optJSONArray("storageDirs")
            val restoredRoots = ArrayList<File>()
            if (cachedRootsArr != null) {
                for (i in 0 until cachedRootsArr.length()) {
                    val p = cachedRootsArr.optString(i, "")
                    if (p.isNotEmpty()) restoredRoots.add(File(p))
                }
            }

            val itemsArr = root.optJSONArray("items") ?: JSONArray()
            val restoredItems = ArrayList<Item>(itemsArr.length())
            for (i in 0 until itemsArr.length()) {
                val obj = itemsArr.optJSONObject(i) ?: continue
                val pathStr = obj.optString("path", "")
                val homeStr = obj.optString("homedir", "")
                if (pathStr.isEmpty() || homeStr.isEmpty()) continue
                if (pathStr in uninstallingPaths) continue
                val savedirStr = obj.optString("savedir", "").takeIf { it.isNotEmpty() }
                val iconStr = obj.optString("icon", "").takeIf { it.isNotEmpty() }
                val errorStr = if (obj.has("error") && !obj.isNull("error")) obj.optString("error") else null
                val item = Item(
                    name = obj.optString("name", File(pathStr).name),
                    path = File(pathStr),
                    homedir = File(homeStr),
                    savedir = savedirStr?.let { File(it) },
                    icon = iconStr?.let { File(it) },
                    error = errorStr,
                    isLinked = obj.optBoolean("isLinked", false)
                )
                if (obj.has("cachedClassifiedId") && !obj.isNull("cachedClassifiedId")) {
                    item.cachedClassifiedId = obj.optString("cachedClassifiedId").takeIf { it.isNotEmpty() }
                }
                if (obj.has("cachedEngine") && !obj.isNull("cachedEngine")) {
                    item.cachedEngine = runCatching { GameEngine.valueOf(obj.optString("cachedEngine")) }.getOrNull()
                }
                if (obj.has("cachedHasMod") && !obj.isNull("cachedHasMod")) {
                    item.cachedHasMod = obj.optBoolean("cachedHasMod")
                }
                item.cachedModInfoResolved = obj.optBoolean("cachedModInfoResolved", false)
                val modObj = obj.optJSONObject("cachedModInfo")
                if (modObj != null) {
                    item.cachedModInfo = InstalledModInfo(
                        version = modObj.optString("version", ""),
                        baseVersion = if (modObj.has("baseVersion") && !modObj.isNull("baseVersion")) {
                            modObj.optString("baseVersion")
                        } else {
                            null
                        },
                        fileId = modObj.optInt("fileId", -1),
                        baseFileId = modObj.optInt("baseFileId", -1),
                        fileName = modObj.optString("fileName", ""),
                        uploadedAt = modObj.optString("uploadedAt", ""),
                        source = modObj.optString("source", "online"),
                        installedAtMs = modObj.optLong("installedAtMs", 0L),
                        kind = modObj.optString("kind", InstalledModInfo.KIND_MOD),
                        group = modObj.optString("group", "")
                    )
                }
                if (obj.has("cachedIconFingerprint") && !obj.isNull("cachedIconFingerprint")) {
                    item.cachedIconFingerprint = obj.optString("cachedIconFingerprint")
                }
                if (obj.has("cachedHasLocalCnMarkers") && !obj.isNull("cachedHasLocalCnMarkers")) {
                    item.cachedHasLocalCnMarkers = obj.optBoolean("cachedHasLocalCnMarkers")
                }
                if (obj.has("cachedHasExplicitNonCnEdition") && !obj.isNull("cachedHasExplicitNonCnEdition")) {
                    item.cachedHasExplicitNonCnEdition = obj.optBoolean("cachedHasExplicitNonCnEdition")
                }
                restoredItems.add(item)
            }

            val sameAppVersion = root.optString("appVersion", "") == currentCacheAppVersion()
            val restoredSnap = HashMap<String, DirSignature>()
            if (sameAppVersion) {
                val snapObj = root.optJSONObject("diskSnapshot")
                if (snapObj != null) {
                    val keys = snapObj.keys()
                    while (keys.hasNext()) {
                        val key = keys.next()
                        val s = snapObj.optJSONObject(key) ?: continue
                        val extraArr = s.optJSONArray("extraMetadataFingerprints")
                        val extraList = ArrayList<String>(extraArr?.length() ?: 0)
                        if (extraArr != null) {
                            for (j in 0 until extraArr.length()) {
                                extraList.add(extraArr.optString(j, ""))
                            }
                        }
                        val saveArr = s.optJSONArray("saveDirEntries")
                        val saveList = ArrayList<String>(saveArr?.length() ?: 0)
                        if (saveArr != null) {
                            for (j in 0 until saveArr.length()) {
                                saveList.add(saveArr.optString(j, ""))
                            }
                        }
                        restoredSnap[key] = DirSignature(
                            dirModified = s.optLong("dirModified", 0L),
                            launchIniName = s.optString("launchIniName", ""),
                            launchIniModified = s.optLong("launchIniModified", 0L),
                            launchIniLength = s.optLong("launchIniLength", 0L),
                            modVersionIniName = s.optString("modVersionIniName", ""),
                            modVersionIniModified = s.optLong("modVersionIniModified", 0L),
                            modVersionIniLength = s.optLong("modVersionIniLength", 0L),
                            system3IniName = s.optString("system3IniName", ""),
                            system3IniModified = s.optLong("system3IniModified", 0L),
                            system3IniLength = s.optLong("system3IniLength", 0L),
                            extraMetadataFingerprints = extraList,
                            iconName = s.optString("iconName", ""),
                            iconModified = s.optLong("iconModified", 0L),
                            iconLength = s.optLong("iconLength", 0L),
                            modMetaModified = s.optLong("modMetaModified", 0L),
                            modMetaLength = s.optLong("modMetaLength", 0L),
                            journalModified = s.optLong("journalModified", 0L),
                            journalLength = s.optLong("journalLength", 0L),
                            saveDirModified = s.optLong("saveDirModified", 0L),
                            saveDirEntries = saveList,
                            selectedBootEntry = s.optString("selectedBootEntry", "")
                        )
                    }
                }
            }

            storageDirs.clear()
            storageDirs.addAll(restoredRoots)
            items.clear()
            items.addAll(restoredItems)
            itemsSnapshot = items.toList()
            diskSnapshot = restoredSnap
            cachePersistedForCurrentVersion = sameAppVersion
        } catch (t: Throwable) {
            Log.w("GameList", "Failed to load startup cache, falling back to full scan", t)
        }
    }

    private fun scheduleStartupCachePersist() {
        val gen = cacheGeneration.get()
        val publicRootStr = publicStorageRoot?.absolutePath.orEmpty()
        val localeTag = AppSettings.resolveLocale(appContext).toLanguageTag()
        val appVersionStr = currentCacheAppVersion()
        val rootsCopy = storageDirs.map { it.absolutePath }
        val itemsCopy = items.toList()
        val snapCopy = HashMap(diskSnapshot)
        val cacheFile = File(appContext.filesDir, STARTUP_CACHE_FILE)
        val tmpFile = File(appContext.filesDir, "$STARTUP_CACHE_FILE.tmp")
        cachePersistedForCurrentVersion = true
        cacheWriteExecutor.execute {
            if (cacheGeneration.get() != gen) return@execute
            try {
                val root = JSONObject()
                    .put("schemaVersion", STARTUP_CACHE_SCHEMA_VERSION)
                    .put("appVersion", appVersionStr)
                    .put("publicRoot", publicRootStr)
                    .put("localeTag", localeTag)
                val rootsArr = JSONArray()
                for (r in rootsCopy) rootsArr.put(r)
                root.put("storageDirs", rootsArr)

                val itemsArr = JSONArray()
                for (item in itemsCopy) {
                    val obj = JSONObject()
                        .put("name", item.name)
                        .put("path", item.path.absolutePath)
                        .put("homedir", item.homedir.absolutePath)
                        .put("savedir", item.savedir?.absolutePath.orEmpty())
                        .put("icon", item.icon?.absolutePath.orEmpty())
                        .put("isLinked", item.isLinked)
                        .put("cachedModInfoResolved", item.cachedModInfoResolved)
                    if (item.error != null) obj.put("error", item.error)
                    item.cachedClassifiedId?.let { obj.put("cachedClassifiedId", it) }
                    item.cachedEngine?.let { obj.put("cachedEngine", it.name) }
                    item.cachedHasMod?.let { obj.put("cachedHasMod", it) }
                    item.cachedModInfo?.let { m ->
                        val mObj = JSONObject()
                            .put("version", m.version)
                            .put("fileId", m.fileId)
                            .put("baseFileId", m.baseFileId)
                            .put("fileName", m.fileName)
                            .put("uploadedAt", m.uploadedAt)
                            .put("source", m.source)
                            .put("installedAtMs", m.installedAtMs)
                            .put("kind", m.kind)
                            .put("group", m.group)
                        if (m.baseVersion != null) mObj.put("baseVersion", m.baseVersion)
                        obj.put("cachedModInfo", mObj)
                    }
                    item.cachedIconFingerprint?.let { obj.put("cachedIconFingerprint", it) }
                    item.cachedHasLocalCnMarkers?.let { obj.put("cachedHasLocalCnMarkers", it) }
                    item.cachedHasExplicitNonCnEdition?.let { obj.put("cachedHasExplicitNonCnEdition", it) }
                    itemsArr.put(obj)
                }
                root.put("items", itemsArr)

                val snapObj = JSONObject()
                for ((k, sig) in snapCopy) {
                    val extraArr = JSONArray()
                    for (e in sig.extraMetadataFingerprints) extraArr.put(e)
                    val saveArr = JSONArray()
                    for (e in sig.saveDirEntries) saveArr.put(e)
                    snapObj.put(
                        k,
                        JSONObject()
                            .put("dirModified", sig.dirModified)
                            .put("launchIniName", sig.launchIniName)
                            .put("launchIniModified", sig.launchIniModified)
                            .put("launchIniLength", sig.launchIniLength)
                            .put("modVersionIniName", sig.modVersionIniName)
                            .put("modVersionIniModified", sig.modVersionIniModified)
                            .put("modVersionIniLength", sig.modVersionIniLength)
                            .put("system3IniName", sig.system3IniName)
                            .put("system3IniModified", sig.system3IniModified)
                            .put("system3IniLength", sig.system3IniLength)
                            .put("extraMetadataFingerprints", extraArr)
                            .put("iconName", sig.iconName)
                            .put("iconModified", sig.iconModified)
                            .put("iconLength", sig.iconLength)
                            .put("modMetaModified", sig.modMetaModified)
                            .put("modMetaLength", sig.modMetaLength)
                            .put("journalModified", sig.journalModified)
                            .put("journalLength", sig.journalLength)
                            .put("saveDirModified", sig.saveDirModified)
                            .put("saveDirEntries", saveArr)
                            .put("selectedBootEntry", sig.selectedBootEntry)
                    )
                }
                root.put("diskSnapshot", snapObj)

                val payload = root.toString()
                synchronized(cacheFileLock) {
                    if (cacheGeneration.get() != gen) return@execute
                    tmpFile.writeText(payload, Charsets.UTF_8)
                    if (!tmpFile.renameTo(cacheFile)) {
                        cacheFile.writeText(payload, Charsets.UTF_8)
                        tmpFile.delete()
                    }
                }
            } catch (t: Throwable) {
                Log.w("GameList", "Failed to persist startup cache", t)
            }
        }
    }

    private data class ScannedGameDir(
        val dir: File,
        val homedir: File,
        val isLinked: Boolean,
        val isInPublicGames: Boolean = false,
        val prelistedChildren: Array<File>? = null
    )

    private fun linkedHomeDir(): File = File(appContext.filesDir, ".xsystem4")

    private fun scanInstalledDirectories(roots: List<File>): List<ScannedGameDir> {
        val shared = AppStorage.publicGamesRoot(appContext)
        val privateNames = HashSet<String>()
        val seenCanonicalPaths = HashSet<String>()
        val result = ArrayList<ScannedGameDir>()
        val scanRoots = AppStorage.gameScanRoots(appContext, roots)
        for (root in scanRoots) {
            val homedir = File(root, ".xsystem4")
            for (game in root.listFiles().orEmpty()) {
                if (game.name.startsWith(".") || !game.isDirectory || game.absolutePath in uninstallingPaths) continue
                val key = AppStorage.gameDirectoryKey(game.name)
                if (root == shared && key in privateNames) continue
                if (root != shared) privateNames.add(key)
                seenCanonicalPaths.add(LinkedGameStorage.normalizePath(game))
                result.add(ScannedGameDir(game, homedir, isLinked = false, isInPublicGames = (root == shared)))
            }
        }
        val linkedHome = linkedHomeDir()
        scannedLinkedStateGen = LinkedGameStorage.stateGeneration()
        for (linked in LinkedGameStorage.resolveLinkedGameDirsWithChildren(appContext, scanRoots)) {
            val linkedDir = linked.dir
            if (linkedDir.absolutePath in uninstallingPaths) continue
            val norm = LinkedGameStorage.normalizePath(linkedDir)
            if (seenCanonicalPaths.add(norm)) {
                result.add(ScannedGameDir(linkedDir, linkedHome, isLinked = true, prelistedChildren = linked.prelistedChildren))
            }
        }
        return result
    }

    private fun isDetectedGameDirectory(dir: File): Boolean =
        GameCatalog.isSystem3xGameDir(dir) || resolveLaunchIniFile(dir).exists()

    private fun resolveSaveDirFor(dir: File): File = Item.resolveSaveDir(appContext, dir)

    private fun recordItemSignature(item: Item) {
        val next = HashMap(diskSnapshot)
        val bootEntry = System4BootEntry.getSelectedEntry(appContext, item.path)
        next[item.path.absolutePath] = computeDirSignature(
            item.path,
            item.savedir ?: resolveSaveDirFor(item.path),
            selectedBootEntry = bootEntry,
            prelistedChildren = null
        )
        diskSnapshot = next
    }

    private fun removeItemSignature(absPath: String) {
        if (absPath in diskSnapshot) {
            val next = HashMap(diskSnapshot)
            next.remove(absPath)
            diskSnapshot = next
        }
    }
    var observer: GameListObserver? = null
    @Volatile
    var installState: InstallState = InstallState.Idle
        private set
    @Volatile
    var isProgressMinimized: Boolean = false
        private set
    @Volatile
    var isRestoringMod: Boolean = false
        private set
    @Volatile
    private var activeInstallResumable: Boolean = false
    @Volatile
    private var cancelDiscardPartial: Boolean = false
    @Volatile
    private var activeTargetGamePath: String? = null
    @Volatile
    var activeTargetGameId: String? = null
        private set
    var lastInstalledItem: Item? = null
        private set

    class InstallFailureException(val msgId: Int) : Exception()

    init {
        if (initialScanAsync) {
            loadStartupCache()
        } else {
            val discovered = discoverMountedStorageDirs(knownRoots = emptySet(), createDummyIfEmpty = true)
            for ((storagePath, _) in discovered) {
                storageDirs.add(storagePath)
                Rance10InstanceManager.cleanupStaleCloneStaging(storagePath)
            }
            val scannedEntries = scanInstalledDirectories(storageDirs)
            val initialSnap = HashMap<String, DirSignature>(scannedEntries.size)
            for (entry in scannedEntries) {
                val children = entry.prelistedChildren ?: entry.dir.listFiles().orEmpty()
                if (!entry.isLinked &&
                    children.none { it.name == AppStorage.NOMEDIA } &&
                    (entry.isInPublicGames || isDetectedGameDirectoryFromChildren(entry.dir, children))
                ) {
                    AppStorage.ensureNoMediaForGameDirectory(appContext, entry.dir)
                }
                val item = Item.fromDirectory(entry.dir, entry.homedir, context, isLinked = entry.isLinked, prelistedChildren = children)
                items.add(item)
                val bootEntry = System4BootEntry.getSelectedEntry(appContext, entry.dir)
                initialSnap[item.path.absolutePath] = computeDirSignature(
                    item.path,
                    item.savedir ?: resolveSaveDirFor(item.path),
                    selectedBootEntry = bootEntry,
                    prelistedChildren = if (item.icon != null && children.none { it.name == item.icon.name }) null else children
                )
            }
            itemsSnapshot = items.toList()
            diskSnapshot = initialSnap
            scheduleStartupCachePersist()
        }
    }

    fun refreshLinkedPathsNow() {
        val scanned = scanInstalledDirectories(ensureStorageDirs())
        val existingByPath = HashMap<String, Item>(items.size)
        for (item in items) {
            existingByPath[item.path.absolutePath] = item
        }
        val nextItems = ArrayList<Item>(scanned.size)
        val nextSnap = HashMap<String, DirSignature>(scanned.size)
        for (entry in scanned) {
            val key = entry.dir.absolutePath
            val prev = existingByPath[key]
            val children = entry.prelistedChildren ?: entry.dir.listFiles().orEmpty()
            val item = if (prev != null && prev.isLinked == entry.isLinked) {
                prev
            } else {
                Item.fromDirectory(entry.dir, entry.homedir, context, isLinked = entry.isLinked, prelistedChildren = children)
            }
            nextItems.add(item)
            val bootEntry = System4BootEntry.getSelectedEntry(appContext, entry.dir)
            nextSnap[key] = computeDirSignature(
                entry.dir,
                item.savedir ?: resolveSaveDirFor(entry.dir),
                selectedBootEntry = bootEntry,
                prelistedChildren = if (item.icon != null && children.none { it.name == item.icon.name }) null else children
            )
        }
        items.clear()
        items.addAll(nextItems)
        diskSnapshot = nextSnap
        bumpDataVersion()
    }

    fun removeLinkedEntry(path: String, type: LinkedEntryType): Boolean {
        val removed = LinkedGameStorage.removeEntry(appContext, path, type)
        if (!removed) return false
        scannedLinkedStateGen = LinkedGameStorage.stateGeneration()
        val scanRoots = AppStorage.gameScanRoots(appContext, ensureStorageDirs())
        val remainingLinkedNorms = LinkedGameStorage.resolveLinkedGameDirs(appContext, scanRoots)
            .mapTo(HashSet()) { LinkedGameStorage.normalizePath(it) }
        val removedKeys = ArrayList<String>()
        items.removeAll { item ->
            if (!item.isLinked) return@removeAll false
            val itemNorm = LinkedGameStorage.normalizePath(item.path)
            val shouldRemove = itemNorm !in remainingLinkedNorms
            if (shouldRemove) {
                removedKeys.add(item.path.absolutePath)
            }
            shouldRemove
        }
        if (removedKeys.isNotEmpty()) {
            val nextSnap = HashMap(diskSnapshot)
            for (k in removedKeys) {
                nextSnap.remove(k)
            }
            diskSnapshot = nextSnap
        }
        bumpDataVersion()
        return true
    }

    fun linkDirectoryAsync(
        dir: File,
        expectedAinName: String? = null,
        targetGameId: String? = null,
        onResult: (LinkApplyResult) -> Unit
    ) {
        scope.launch {
            val (result, builtItems, newSnaps) = withContext(Dispatchers.IO) {
                val res = LinkedGameStorage.linkDirectory(
                    context = appContext,
                    dir = dir,
                    expectedAinName = expectedAinName,
                    targetGameId = targetGameId
                )
                if (res.error != null) {
                    Triple(res, emptyList<Item>(), emptyMap<String, DirSignature>())
                } else {
                    val homedir = linkedHomeDir()
                    val created = ArrayList<Item>(res.addedGames.size)
                    val snaps = HashMap<String, DirSignature>(res.addedGames.size)
                    for (g in res.addedGames) {
                        val canonicalGame = File(LinkedGameStorage.normalizePath(g))
                        val children = canonicalGame.listFiles().orEmpty()
                        val item = Item.fromDirectory(canonicalGame, homedir, context, isLinked = true, prelistedChildren = children)
                        created.add(item)
                        val bootEntry = System4BootEntry.getSelectedEntry(appContext, canonicalGame)
                        snaps[canonicalGame.absolutePath] = computeDirSignature(
                            canonicalGame,
                            item.savedir ?: resolveSaveDirFor(canonicalGame),
                            selectedBootEntry = bootEntry,
                            prelistedChildren = children
                        )
                    }
                    Triple(res, created, snaps)
                }
            }
            if (result.error == null && builtItems.isNotEmpty()) {
                val nextSnap = HashMap(diskSnapshot)
                var changed = false
                for (created in builtItems) {
                    val norm = LinkedGameStorage.normalizePath(created.path)
                    val existingIdx = items.indexOfFirst { LinkedGameStorage.normalizePath(it.path) == norm }
                    if (existingIdx >= 0) {
                        if (items[existingIdx].isLinked) {
                            items[existingIdx] = created
                            nextSnap[created.path.absolutePath] =
                                newSnaps[created.path.absolutePath] ?: computeDirSignature(created.path, created.savedir)
                            changed = true
                        }
                    } else {
                        items.add(created)
                        nextSnap[created.path.absolutePath] =
                            newSnaps[created.path.absolutePath] ?: computeDirSignature(created.path, created.savedir)
                        changed = true
                    }
                }
                if (changed) {
                    diskSnapshot = nextSnap
                    bumpDataVersion()
                }
                lastInstalledItem = builtItems.firstOrNull()
            }
            onResult(result)
        }
    }

    private data class DiskSyncResult(
        val newStorageDirs: List<File>,
        val rebuiltItems: List<Item>,
        val newSnap: Map<String, DirSignature>,
        val itemsChanged: Boolean
    )

    fun syncFromDiskAsync(onChanged: () -> Unit) {
        if (installState !is InstallState.Idle || installJob?.isActive == true || isRestoringMod) return
        syncChangeCallbacks.add(onChanged)
        if (syncJob?.isActive == true) return
        val startVersion = dataVersion
        val runMaintenance = needsInitialMaintenance
        val prevRoots = storageDirs.map { it.absolutePath }
        val prevRootSet = if (runMaintenance) emptySet() else prevRoots.toHashSet()
        val existingByPath = HashMap<String, Item>(items.size)
        for (item in items) {
            existingByPath[item.path.absolutePath] = item
        }
        val prevSnap = diskSnapshot
        syncJob = scope.launch {
            try {
                val result = withContext(Dispatchers.IO) {
                    val discovered = discoverMountedStorageDirs(knownRoots = prevRootSet, createDummyIfEmpty = runMaintenance)
                    val newStorageDirs = discovered.map { it.first }
                    if (runMaintenance) {
                        for (storagePath in newStorageDirs) {
                            Rance10InstanceManager.cleanupStaleCloneStaging(storagePath)
                        }
                    }
                    val newRootPaths = newStorageDirs.map { it.absolutePath }
                    val scannedEntries = scanInstalledDirectories(newStorageDirs)
                    val newSnap = HashMap<String, DirSignature>(scannedEntries.size)
                    val listedByPath = HashMap<String, Array<out File>>(scannedEntries.size)
                    var linkedFlagChanged = false
                    var needsItemRevalidation = false
                    for (entry in scannedEntries) {
                        val path = entry.dir
                        val children = entry.prelistedChildren ?: path.listFiles().orEmpty()
                        listedByPath[path.absolutePath] = children
                        if (!entry.isLinked &&
                            children.none { it.name == AppStorage.NOMEDIA } &&
                            (entry.isInPublicGames || isDetectedGameDirectoryFromChildren(path, children))
                        ) {
                            AppStorage.ensureNoMediaForGameDirectory(appContext, path)
                        }
                        val existing = existingByPath[path.absolutePath]
                        if (existing != null && existing.isLinked != entry.isLinked) {
                            linkedFlagChanged = true
                        }
                        if (existing != null && (existing.error != null || (existing.icon != null && !existing.icon.isFile))) {
                            needsItemRevalidation = true
                        }
                        val saveDir = existing?.savedir ?: resolveSaveDirFor(path)
                        val bootEntry = System4BootEntry.getSelectedEntry(appContext, path)
                        newSnap[path.absolutePath] = computeDirSignature(path, saveDir, bootEntry, children)
                    }
                    val itemsUnchanged = !linkedFlagChanged &&
                        !needsItemRevalidation &&
                        newSnap == prevSnap &&
                        newSnap.size == existingByPath.size
                    if (itemsUnchanged && newRootPaths == prevRoots) {
                        return@withContext null
                    }
                    val rebuilt = ArrayList<Item>(scannedEntries.size)
                    val ctx = context
                    var anyItemDiff = linkedFlagChanged || scannedEntries.size != existingByPath.size
                    for (entry in scannedEntries) {
                        val dir = entry.dir
                        val homedir = entry.homedir
                        val key = dir.absolutePath
                        val prevItem = existingByPath[key]
                        val prevIconMissing = prevItem?.icon != null && !prevItem.icon.isFile
                        val prevReusable = prevItem != null &&
                            prevItem.isLinked == entry.isLinked &&
                            prevItem.error == null &&
                            !prevIconMissing &&
                            prevSnap[key] == newSnap[key]
                        if (prevReusable) {
                            rebuilt.add(prevItem!!)
                        } else {
                            val children = listedByPath[key]
                            val rebuiltItem = Item.fromDirectory(dir, homedir, ctx, isLinked = entry.isLinked, prelistedChildren = children)
                            rebuilt.add(rebuiltItem)
                            if (prevIconMissing ||
                                prevItem != rebuiltItem ||
                                prevItem.cachedClassifiedId != rebuiltItem.cachedClassifiedId ||
                                prevItem.cachedEngine != rebuiltItem.cachedEngine ||
                                prevItem.cachedHasMod != rebuiltItem.cachedHasMod ||
                                prevItem.cachedModInfo != rebuiltItem.cachedModInfo ||
                                prevItem.cachedIconFingerprint != rebuiltItem.cachedIconFingerprint ||
                                prevItem.cachedHasLocalCnMarkers != rebuiltItem.cachedHasLocalCnMarkers ||
                                prevItem.cachedHasExplicitNonCnEdition != rebuiltItem.cachedHasExplicitNonCnEdition
                            ) {
                                anyItemDiff = true
                            }
                            // Refresh signature in case Item.fromDirectory extracted .xsystem4.ico or created savedir.
                            val bootEntry = System4BootEntry.getSelectedEntry(appContext, dir)
                            val postChildren = if (rebuiltItem.icon != null && children?.none { it.name == rebuiltItem.icon.name } == true) {
                                null
                            } else {
                                children
                            }
                            newSnap[key] = computeDirSignature(
                                dir,
                                rebuiltItem.savedir ?: resolveSaveDirFor(dir),
                                bootEntry,
                                postChildren
                            )
                        }
                    }
                    DiskSyncResult(newStorageDirs, rebuilt, newSnap, anyItemDiff)
                }
                val callbacks = ArrayList(syncChangeCallbacks)
                syncChangeCallbacks.clear()
                if (runMaintenance) {
                    needsInitialMaintenance = false
                }
                if (result != null &&
                    dataVersion == startVersion &&
                    installState is InstallState.Idle &&
                    installJob?.isActive != true &&
                    !isRestoringMod
                ) {
                    hasCompletedInitialDiskScan = true
                    storageDirs.clear()
                    storageDirs.addAll(result.newStorageDirs)
                    items.clear()
                    items.addAll(result.rebuiltItems)
                    diskSnapshot = result.newSnap
                    bumpDataVersion()
                    if (result.itemsChanged) {
                        for (cb in callbacks) {
                            cb()
                        }
                    }
                } else if (result == null && dataVersion == startVersion) {
                    hasCompletedInitialDiskScan = true
                    if (!cachePersistedForCurrentVersion) {
                        scheduleStartupCachePersist()
                    }
                }
            } catch (e: CancellationException) {
                syncChangeCallbacks.clear()
                throw e
            }
        }
    }

    fun close() {
        if (installState !is InstallState.Installing && installJob?.isActive != true && !isRestoringMod) {
            isClosed = true
            observer = null
            scope.cancel()
        }
    }

    internal fun canRelocateStorage(): Boolean =
        installState !is InstallState.Installing && installJob?.isActive != true && !isRestoringMod &&
            !UncensoredPatchManager.isAnyDownloading() &&
            retiringBarrierJob?.isActive != true && uninstallingPaths.isEmpty()

    fun minimizeInstallProgress() {
        if (installState is InstallState.Installing) {
            isProgressMinimized = true
            InstallForegroundService.flushLatestNotification(context)
        }
    }

    fun restoreInstallProgress() {
        isProgressMinimized = false
    }

    fun isInstallingInto(item: Item): Boolean {
        return installState is InstallState.Installing && activeTargetGamePath == item.path.path
    }

    fun isInstallingForGame(gameId: String): Boolean {
        return installState is InstallState.Installing && activeTargetGameId == gameId
    }

    fun pauseInstall() {
        finishActiveByUser(discardPartial = false)
    }

    fun cancelInstall() {
        finishActiveByUser(discardPartial = true)
    }

    private fun finishActiveByUser(discardPartial: Boolean) {
        val active = installState as? InstallState.Installing ?: return
        if (!active.cancellable) return
        if (!discardPartial && !active.resumable) return
        cancelDiscardPartial = discardPartial
        val gen = activeSessionGen
        val job = installJob
        val abort = activeAbortHandle
        val evictFn = activeEvictPartial
        val prevBarrier = retiringBarrierJob

        installJob = null
        activeAbortHandle = null
        activeEvictPartial = null

        abort?.abort()
        job?.cancel()

        val initialTrash = if (discardPartial && evictFn != null) {
            evictFn.invoke()
        } else {
            emptyList()
        }

        retiringBarrierJob = backgroundCleanupScope.launch(Dispatchers.IO) {
            try {
                prevBarrier?.join()
            } catch (_: Throwable) {
            }
            try {
                job?.join()
            } catch (_: Throwable) {
            }
            if (discardPartial && evictFn != null) {
                val lateTrash = evictFn.invoke()
                val allTrash = ArrayList<File>(initialTrash.size + lateTrash.size).apply {
                    addAll(initialTrash)
                    addAll(lateTrash)
                }
                if (allTrash.isNotEmpty()) {
                    backgroundCleanupScope.launch(Dispatchers.IO) {
                        for (t in allTrash) {
                            try {
                                t.deleteRecursively()
                            } catch (_: Throwable) {
                            }
                        }
                    }
                }
            }
        }

        setInstallCancelled(gen, wasPaused = !discardPartial)
    }

    private fun deleteDirAsyncViaTrash(dir: File?) {
        val trashed = OnlineInstaller.evictFileToTrash(dir) ?: return
        backgroundCleanupScope.launch(Dispatchers.IO) {
            try {
                trashed.deleteRecursively()
            } catch (_: Throwable) {
            }
        }
    }

    private fun beginInstallSession(
        notifTitle: String,
        initialProgress: String?,
        initialPermille: Int? = null,
        cancellable: Boolean = false,
        resumable: Boolean = false,
        targetGamePath: String? = null,
        notifModManagerPath: String? = null,
        targetGameId: String? = null,
        evictPartialOnCancel: (() -> List<File>)? = null
    ): Pair<Long, InstallAbortHandle> {
        val gen = ++activeSessionGen
        val abort = InstallAbortHandle()
        activeAbortHandle = abort
        activeEvictPartial = evictPartialOnCancel
        lastInstalledItem = null
        isProgressMinimized = false
        activeInstallResumable = resumable
        cancelDiscardPartial = false
        activeTargetGamePath = targetGamePath
        activeTargetGameId = targetGameId
        InstallForegroundService.pauseCallback = { pauseInstall() }
        InstallForegroundService.cancelCallback = { cancelInstall() }
        installState = InstallState.Installing(
            progress = initialProgress,
            permille = initialPermille,
            cancellable = cancellable,
            resumable = resumable
        )
        InstallForegroundService.startSession(
            context = context,
            title = notifTitle,
            initialText = initialProgress,
            initialPermille = initialPermille,
            isCancellable = cancellable,
            isResumable = resumable,
            targetGamePathForMod = notifModManagerPath,
            targetGameId = targetGameId
        )
        return gen to abort
    }

    fun installOnlineBaseGame(
        cdnBaseUrl: String = OnlineInstaller.RANCE10_CDN_URL,
        targetGameId: String = GameCatalog.ID_RANCE10
    ) {
        if (installState is InstallState.Installing || installJob?.isActive == true) return
        val storagePath = primaryStorageDir()
        val resolvedStaging = java.util.concurrent.atomic.AtomicReference<File?>(null)
        val prevBarrier = retiringBarrierJob
        val (sessionGen, abortHandle) = beginInstallSession(
            notifTitle = context.getString(R.string.notif_title_base_online),
            initialProgress = context.getString(R.string.online_fetching_manifest),
            initialPermille = null,
            cancellable = true,
            resumable = true,
            targetGameId = targetGameId,
            evictPartialOnCancel = {
                OnlineInstaller.evictBaseStagingToTrash(storagePath, targetGameId, resolvedStaging.get())
            }
        )
        val mainHandler = Handler(Looper.getMainLooper())
        installJob = scope.launch {
            try {
                val path = withContext(Dispatchers.IO) {
                    try {
                        prevBarrier?.join()
                    } catch (_: Throwable) {
                    }
                    val myJob = kotlin.coroutines.coroutineContext[Job]
                    AppStorage.ensureNoMediaForPublicStorage(appContext)
                    OnlineInstaller.installBaseGameFromCloud(
                        context = context,
                        storagePath = storagePath,
                        cdnBaseUrl = cdnBaseUrl,
                        abortHandle = abortHandle,
                        onStagingDirReady = { resolvedStaging.set(it) },
                        checkCancelled = {
                            if (abortHandle.isAborted || myJob?.isActive == false) {
                                throw CancellationException()
                            }
                        },
                        onProgress = { update ->
                            mainHandler.post {
                                if (!abortHandle.isAborted && myJob?.isActive == true) {
                                    setInstallProgress(
                                        sessionGen,
                                        update.text,
                                        update.permille,
                                        cancellable = true,
                                        resumable = true
                                    )
                                }
                            }
                        }
                    ).also { installedDir ->
                        AppStorage.ensureNoMediaForPublicStorage(appContext)
                        AppStorage.ensureNoMediaForGameDirectory(
                            appContext,
                            installedDir,
                            recursive = true,
                            rescanExisting = true
                        )
                    }
                }
                val homedir = File(storagePath, ".xsystem4")
                val created = Item.fromDirectory(path, homedir, context)
                // A re-install refreshes the existing directory in place; don't list it twice.
                items.removeAll { it.path.canonicalFile == path.canonicalFile }
                items.add(created)
                recordItemSignature(created)
                bumpDataVersion()
                lastInstalledItem = created
                setInstallSucceeded(sessionGen)
            } catch (_: CancellationException) {
                val discard = cancelDiscardPartial
                if (discard && sessionGen == activeSessionGen) {
                    val trashed = OnlineInstaller.evictBaseStagingToTrash(storagePath, targetGameId, resolvedStaging.get())
                    if (trashed.isNotEmpty()) {
                        scope.launch(Dispatchers.IO) {
                            for (t in trashed) {
                                try {
                                    t.deleteRecursively()
                                } catch (_: Throwable) {
                                }
                            }
                        }
                    }
                }
                setInstallCancelled(sessionGen, wasPaused = !discard)
            } catch (e: InstallFailureException) {
                setInstallFailed(sessionGen, e.msgId)
            } catch (e: Exception) {
                Log.e("GameList", "Failed to install base game online", e)
                val stagingDir = resolvedStaging.get()
                try {
                    withContext(Dispatchers.IO) {
                        ErrorReportKit.recordOnlineInstallError(
                            context = appContext,
                            targetGameId = targetGameId,
                            cdnBaseUrl = cdnBaseUrl,
                            storageDir = storagePath,
                            stagingDir = stagingDir,
                            throwable = e
                        )
                    }
                } catch (ce: CancellationException) {
                    throw ce
                } catch (_: Throwable) {
                }
                setInstallFailed(sessionGen, R.string.online_download_error)
            }
        }
    }

    fun allExistingDirectoryNames(): Set<String> {
        val names = HashSet<String>()
        val roots = LinkedHashSet<File>(storageDirs)
        for ((mountedRoot, _) in discoverMountedStorageDirs(knownRoots = emptySet(), createDummyIfEmpty = false)) {
            roots.add(mountedRoot)
        }
        for (root in roots) {
            root.listFiles()?.forEach { child ->
                if (!child.name.startsWith(".")) {
                    names.add(child.name)
                }
            }
        }
        for (item in items) {
            names.add(item.path.name)
            item.savedir?.name?.let { names.add(it.removeSuffix(Item.DAISENGOKU_SAVE_DIR_SUFFIX)) }
        }
        names.addAll(LinkedGameStorage.reservedSaveDirNames(appContext))
        return names
    }

    fun cloneRance10Directory(
        sourceItem: Item,
        targetDirName: String,
        cleanVanilla: Boolean
    ): Boolean = cloneGameDirectory(GameCatalog.ID_RANCE10, sourceItem, targetDirName, cleanVanilla)

    fun cloneGameDirectory(
        targetGameId: String,
        sourceItem: Item,
        targetDirName: String,
        cleanVanilla: Boolean
    ): Boolean {
        if (installState is InstallState.Installing || installJob?.isActive == true || isRestoringMod) {
            return false
        }
        val parentDir = cloneInstallRoot(sourceItem)
        val extraUsedNames = allExistingDirectoryNames()
        val validation = Rance10InstanceManager.validateDirName(parentDir, targetDirName, extraUsedNames)
        if (!validation.isValid) {
            return false
        }
        val finalName = validation.sanitizedName
        val stagingRef = java.util.concurrent.atomic.AtomicReference<File?>(null)
        val committedDirRef = java.util.concurrent.atomic.AtomicReference<File?>(null)
        val prevBarrier = retiringBarrierJob
        val notifTitleRes = if (targetGameId == GameCatalog.ID_SENGOKU_RANCE) {
            R.string.hub_create_instance_notif_title_sengokurance
        } else {
            R.string.hub_create_instance_notif_title
        }
        val (sessionGen, abortHandle) = beginInstallSession(
            notifTitle = context.getString(notifTitleRes),
            initialProgress = context.getString(R.string.hub_create_instance_preparing, finalName),
            initialPermille = 0,
            cancellable = true,
            resumable = false,
            targetGameId = targetGameId,
            evictPartialOnCancel = {
                listOfNotNull(stagingRef.get(), committedDirRef.get())
                    .mapNotNull { OnlineInstaller.evictFileToTrash(it) }
            }
        )
        val mainHandler = Handler(Looper.getMainLooper())
        installJob = scope.launch {
            try {
                val createdDir = withContext(Dispatchers.IO) {
                    try {
                        prevBarrier?.join()
                    } catch (_: Throwable) {
                    }
                    val myJob = kotlin.coroutines.coroutineContext[Job]
                    AppStorage.ensureNoMediaForPublicStorage(appContext)
                    val plan = Rance10InstanceManager.planCopy(sourceItem.path, cleanVanilla)
                    var lastReportMs = 0L
                    Rance10InstanceManager.executeCopy(
                        plan = plan,
                        parentDir = parentDir,
                        targetDirName = finalName,
                        onStagingDirCreated = {
                            stagingRef.set(it)
                            AppStorage.ensureNoMediaForStagingDirectory(appContext, it)
                        },
                        checkCancelled = {
                            if (abortHandle.isAborted || myJob?.isActive == false) {
                                throw CancellationException()
                            }
                        },
                        onProgress = { done, total, relFile ->
                            val now = android.os.SystemClock.uptimeMillis()
                            if (now - lastReportMs >= 100L || done >= total) {
                                lastReportMs = now
                                val pct = ((done * 100L) / total.coerceAtLeast(1L)).toInt().coerceIn(0, 100)
                                val pm = ((done * 1000L) / total.coerceAtLeast(1L)).toInt().coerceIn(0, 1000)
                                val text = context.getString(
                                    R.string.hub_create_instance_progress,
                                    finalName,
                                    pct,
                                    OnlineInstaller.formatSize(done),
                                    OnlineInstaller.formatSize(total),
                                    relFile
                                )
                                mainHandler.post {
                                    if (!abortHandle.isAborted && myJob?.isActive == true) {
                                        setInstallProgress(
                                            sessionGen,
                                            text,
                                            pm,
                                            cancellable = true,
                                            resumable = false
                                        )
                                    }
                                }
                            }
                        },
                        extraUsedNames = extraUsedNames,
                        onFinalDirCommitted = { committedDirRef.set(it) }
                    ).also { clonedDir ->
                        AppStorage.ensureNoMediaForPublicStorage(appContext)
                        AppStorage.ensureNoMediaForGameDirectory(
                            appContext,
                            clonedDir,
                            recursive = true,
                            rescanExisting = true
                        )
                    }
                }
                committedDirRef.set(null)
                val homedir = File(parentDir, ".xsystem4")
                val created = Item.fromDirectory(createdDir, homedir, context)
                items.removeAll { it.path.canonicalFile == createdDir.canonicalFile }
                items.add(created)
                recordItemSignature(created)
                bumpDataVersion()
                lastInstalledItem = created
                GameHubActivity.persistSelectedInstancePath(context, targetGameId, created.path.path)
                setInstallSucceeded(sessionGen)
            } catch (_: CancellationException) {
                val staged = stagingRef.get()
                if (staged != null && staged.exists()) {
                    deleteDirAsyncViaTrash(staged)
                }
                val committed = committedDirRef.getAndSet(null)
                if (committed != null && committed.exists()) {
                    deleteDirAsyncViaTrash(committed)
                }
                setInstallCancelled(sessionGen, wasPaused = false)
            } catch (e: InstallFailureException) {
                setInstallFailed(sessionGen, e.msgId)
            } catch (e: Exception) {
                Log.e("GameList", "Failed to clone game directory ($targetGameId)", e)
                setInstallFailed(sessionGen, R.string.hub_create_instance_failed)
            }
        }
        return true
    }

    internal fun cloneInstallRoot(sourceItem: Item): File =
        if (sourceItem.isLinked) {
            AppStorage.publicGamesRoot(appContext) ?: primaryStorageDir()
        } else {
            AppStorage.publicGamesRoot(appContext) ?: sourceItem.path.parentFile ?: primaryStorageDir()
        }

    private fun writableStagingRootFor(targetItem: Item): File =
        if (targetItem.isLinked) {
            ensureStorageDirs().firstOrNull() ?: appContext.cacheDir
        } else {
            targetItem.path.parentFile ?: primaryStorageDir()
        }

    fun installDirectory(
        uri: Uri,
        expectedAinName: String? = null,
        targetGameId: String? = null
    ) {
        if (installState is InstallState.Installing || installJob?.isActive == true) return
        val prevBarrier = retiringBarrierJob
        val (sessionGen, abortHandle) = beginInstallSession(
            notifTitle = context.getString(R.string.notif_title_local_game),
            initialProgress = null,
            cancellable = true,
            resumable = false,
            targetGameId = targetGameId
        )
        installJob = scope.launch {
            try {
                val storage = primaryStorageDir()
                val path = withContext(Dispatchers.IO) {
                    try {
                        prevBarrier?.join()
                    } catch (_: Throwable) {
                    }
                    AppStorage.ensureNoMediaForPublicStorage(appContext)
                    val imported = NativeGameImport.copyTree(
                        context = context,
                        tree = uri,
                        storage = storage,
                        expectedAinName = expectedAinName,
                        targetGameId = targetGameId
                    ) { progress ->
                        if (abortHandle.isAborted) throw CancellationException()
                        withContext(Dispatchers.Main) {
                            setInstallProgress(sessionGen, progress, cancellable = true, resumable = false)
                        }
                    }
                    val classifiedId = GameCatalog.classifyDirectory(imported, imported.name)
                    val isRance02 = classifiedId == GameCatalog.ID_RANCE02
                    mergeInstallSetData(listOf(imported), imported, skipRance02Bloat = isRance02) {
                        if (abortHandle.isAborted) throw CancellationException()
                    }
                    if (classifiedId == GameCatalog.ID_GALZOO) {
                        mergeGalzooCompanionData(listOf(imported), imported) {
                            if (abortHandle.isAborted) throw CancellationException()
                        }
                    }
                    if (isRance02 ||
                        classifiedId == GameCatalog.ID_RANCE04 ||
                        classifiedId == GameCatalog.ID_KICHIKUOU ||
                        classifiedId == GameCatalog.ID_DAIAKUJI ||
                        classifiedId == GameCatalog.ID_EVENICLE2 ||
                        classifiedId == GameCatalog.ID_ESCALAYER_REBOOT ||
                        classifiedId == GameCatalog.ID_RANCE06 ||
                        classifiedId == GameCatalog.ID_GALZOO ||
                        classifiedId == GameCatalog.ID_IXSEAL ||
                        classifiedId == GameCatalog.ID_HARUKA ||
                        classifiedId == GameCatalog.ID_TSUMASHIBORI ||
                        classifiedId == GameCatalog.ID_TSUMAMIGUI3
                    ) {
                        pruneRedundantBaseBloat(imported)
                    }
                    maybeRecordPreinstalledModMeta(imported, uri)
                    AppStorage.ensureNoMediaForPublicStorage(appContext)
                    AppStorage.ensureNoMediaForGameDirectory(
                        appContext,
                        imported,
                        recursive = true,
                        rescanExisting = true
                    )
                    imported
                }
                val created = Item.fromDirectory(path, File(storage, ".xsystem4"), context)
                items.add(created)
                recordItemSignature(created)
                bumpDataVersion()
                lastInstalledItem = created
                setInstallSucceeded(sessionGen)
            } catch (_: CancellationException) {
                setInstallCancelled(sessionGen, wasPaused = false)
            } catch (e: InstallFailureException) {
                setInstallFailed(sessionGen, e.msgId)
            } catch (e: Exception) {
                Log.e("GameList", "Failed to import game directory", e)
                setInstallFailed(sessionGen, R.string.directory_import_error)
            }
        }
    }

    fun installArchive(
        uri: Uri,
        expectedAinName: String? = null,
        targetGameId: String? = null
    ) {
        if (installState is InstallState.Installing || installJob?.isActive == true) return
        val prevBarrier = retiringBarrierJob
        val (sessionGen, abortHandle) = beginInstallSession(
            notifTitle = context.getString(R.string.notif_title_local_game),
            initialProgress = null,
            cancellable = true,
            resumable = false,
            targetGameId = targetGameId
        )
        val mainHandler = Handler(Looper.getMainLooper())
        installJob = scope.launch {
            try {
                val storagePath = primaryStorageDir()
                val path = withContext(Dispatchers.IO) {
                    try {
                        prevBarrier?.join()
                    } catch (_: Throwable) {
                    }
                    val myJob = kotlin.coroutines.coroutineContext[Job]
                    AppStorage.ensureNoMediaForPublicStorage(appContext)
                    val extracted = doInstallArchive(
                        uri = uri,
                        storagePath = storagePath,
                        sessionGen = sessionGen,
                        expectedAinName = expectedAinName,
                        targetGameId = targetGameId,
                        checkCancelled = {
                            if (abortHandle.isAborted || myJob?.isActive == false) {
                                throw CancellationException()
                            }
                        }
                    ) { msg ->
                        mainHandler.post {
                            if (!abortHandle.isAborted && myJob?.isActive == true) {
                                setInstallProgress(sessionGen, msg, cancellable = true, resumable = false)
                            }
                        }
                    }
                    maybeRecordPreinstalledModMeta(extracted, uri)
                    AppStorage.ensureNoMediaForPublicStorage(appContext)
                    AppStorage.ensureNoMediaForGameDirectory(
                        appContext,
                        extracted,
                        recursive = true,
                        rescanExisting = true
                    )
                    extracted
                }
                val homedir = File(storagePath, ".xsystem4")
                val created = Item.fromDirectory(path, homedir, context)
                items.add(created)
                recordItemSignature(created)
                bumpDataVersion()
                lastInstalledItem = created
                setInstallSucceeded(sessionGen)
            } catch (_: CancellationException) {
                setInstallCancelled(sessionGen, wasPaused = false)
            } catch (e: InstallFailureException) {
                setInstallFailed(sessionGen, e.msgId)
            } catch (e: Exception) {
                Log.e("GameList", "Failed to extract game archive", e)
                setInstallFailed(sessionGen, R.string.zip_extraction_error)
            }
        }
    }

    fun consumeInstallResult() {
        if (installState is InstallState.Succeeded ||
            installState is InstallState.Cancelled ||
            installState is InstallState.Failed
        ) {
            installState = InstallState.Idle
            InstallForegroundService.clearResultNotification(context)
        }
    }

    private fun setInstallProgress(
        sessionGen: Long,
        progress: String,
        permille: Int? = null,
        cancellable: Boolean = false,
        resumable: Boolean = false
    ) {
        if (sessionGen != activeSessionGen) return
        installState = InstallState.Installing(progress, permille, cancellable, resumable)
        InstallForegroundService.updateProgress(
            context = context,
            text = progress,
            newPermille = permille,
            isCancellable = cancellable,
            isResumable = resumable
        )
        observer?.onInstallProgress(progress)
    }

    private fun setInstallSucceeded(sessionGen: Long) {
        if (sessionGen != activeSessionGen) return
        activeSessionGen++
        installJob = null
        activeAbortHandle = null
        activeEvictPartial = null
        val postNotif = observer == null || isProgressMinimized
        isProgressMinimized = false
        activeTargetGamePath = null
        activeTargetGameId = null
        installState = InstallState.Succeeded
        InstallForegroundService.finishSessionSucceeded(context, postResultNotification = postNotif)
        observer?.onInstallSuccess()
    }

    private fun setInstallCancelled(sessionGen: Long, wasPaused: Boolean) {
        if (sessionGen != activeSessionGen) return
        activeSessionGen++
        installJob = null
        activeAbortHandle = null
        activeEvictPartial = null
        val inBackground = observer == null || isProgressMinimized
        val pausedOutcome = wasPaused && activeInstallResumable
        isProgressMinimized = false
        activeTargetGamePath = null
        activeTargetGameId = null
        InstallForegroundService.finishSessionCancelled(context)
        if (inBackground) {
            installState = InstallState.Idle
            val toastMsg = if (pausedOutcome) {
                R.string.online_download_paused_toast
            } else {
                R.string.install_cancelled_toast
            }
            val toastLen = if (pausedOutcome) Toast.LENGTH_LONG else Toast.LENGTH_SHORT
            Toast.makeText(context, toastMsg, toastLen).show()
            observer?.onInstallCancelled()
        } else {
            installState = InstallState.Cancelled(paused = pausedOutcome)
            observer?.onInstallCancelled()
        }
    }

    private fun setInstallFailed(sessionGen: Long, msgId: Int) {
        if (sessionGen != activeSessionGen) return
        activeSessionGen++
        installJob = null
        activeAbortHandle = null
        activeEvictPartial = null
        val postNotif = observer == null || isProgressMinimized
        isProgressMinimized = false
        activeTargetGamePath = null
        activeTargetGameId = null
        installState = InstallState.Failed(msgId)
        InstallForegroundService.finishSessionFailed(
            context = context,
            errorMsg = context.getString(msgId),
            postResultNotification = postNotif
        )
        observer?.onInstallFailure(msgId)
    }

    private fun shouldSkipBaseInstallEntry(relPath: String): Boolean =
        shouldSkipBaseInstallEntryInternal(relPath)

    private fun isSystem4GameRoot(dir: File): Boolean =
        io.github.kichikuou.xsystem4.isSystem4GameRoot(dir)

    private fun isSystem3GameRoot(dir: File): Boolean =
        io.github.kichikuou.xsystem4.isSystem3GameRoot(dir)

    private fun findGameRootDir(
        root: File,
        expectedAinName: String?,
        targetGameId: String? = null
    ): File? = findGameRootDirInternal(root, expectedAinName, targetGameId)

    /** Merges multi-disc System 3.x sibling directories (e.g. Disc1/GAMEDATA .. Disc3/GAMEDATA). */
    private fun mergeSiblingFloppyAssets(
        siblingExtractDir: File,
        primaryGameDir: File,
        checkCancelled: () -> Unit
    ) {
        val allowedExts = setOf("dat", "bmp", "ini")
        val existingLower = primaryGameDir.listFiles()
            ?.map { it.name.lowercase() }
            ?.toMutableSet()
            ?: mutableSetOf()
        siblingExtractDir.walkTopDown()
            .filter { it.isDirectory }
            .forEach { dir ->
                checkCancelled()
                val files = dir.listFiles()?.filter { it.isFile }.orEmpty()
                if (files.any { it.name.equals("ADISK.DAT", ignoreCase = true) }) return@forEach
                for (f in files) {
                    checkCancelled()
                    val ext = f.extension.lowercase()
                    if (ext !in allowedExts) continue
                    val key = f.name.lowercase()
                    if (key in existingLower) continue
                    f.copyTo(File(primaryGameDir, f.name), overwrite = false)
                    existingLower.add(key)
                }
            }
    }

    private fun mergeSiblingMultiDiscDirs(
        searchRoot: File,
        primaryDir: File,
        checkCancelled: () -> Unit
    ) {
        mergeSiblingMultiDiscDirsInternal(searchRoot, primaryDir, checkCancelled)
    }

    private fun overlayPatchUpdatesIfPresent(searchRoots: List<File>, destGameDir: File, checkCancelled: () -> Unit) {
        val destAinNames = destGameDir.listFiles()
            ?.filter { it.isFile && it.name.endsWith(".ain", true) }
            ?.map { it.name }
            .orEmpty()
        val destCanonical = destGameDir.canonicalPath
        val patchDirs = mutableListOf<File>()
        for (root in searchRoots) {
            if (!root.exists()) continue
            root.walkTopDown()
                .filter { d ->
                    d.isDirectory && !d.canonicalPath.startsWith(destCanonical) && run {
                        val p = d.path.replace('\\', '/').lowercase()
                        p.endsWith("/updatefiles/files/commonfiles") || p.endsWith("/commonfiles")
                    }
                }
                .forEach { patchDirs.add(it) }
        }
        for (pdir in patchDirs) {
            val files = pdir.listFiles()?.filter { it.isFile }.orEmpty()
            val hasAin = files.any { it.name.endsWith(".ain", true) }
            if (destAinNames.isNotEmpty() && hasAin &&
                files.none { f -> destAinNames.any { f.name.equals(it, true) } }
            ) continue
            pdir.walkTopDown().forEach { f ->
                checkCancelled()
                val rel = f.relativeTo(pdir).path.replace('\\', '/')
                if (rel.isEmpty() || NativeGameImport.skip(rel)) return@forEach
                val out = File(destGameDir, rel)
                if (f.isDirectory) {
                    out.mkdirs()
                } else if (f.isFile) {
                    out.parentFile?.mkdirs()
                    f.copyTo(out, overwrite = true)
                }
            }
        }
    }

    private fun doInstallArchive(
        uri: Uri,
        storagePath: File,
        sessionGen: Long,
        expectedAinName: String? = null,
        targetGameId: String? = null,
        checkCancelled: () -> Unit,
        progressCallback: (String) -> Unit
    ): File {
        val isRance02Target = targetGameId == GameCatalog.ID_RANCE02
        val isRance06Target = targetGameId == GameCatalog.ID_RANCE06
        val isGalzooTarget = targetGameId == GameCatalog.ID_GALZOO
        val isKichikuouTarget = targetGameId == GameCatalog.ID_KICHIKUOU
        val isDaiakujiTarget = targetGameId == GameCatalog.ID_DAIAKUJI
        val isEvenicle2Target = targetGameId == GameCatalog.ID_EVENICLE2
        val isEscalayerRebootTarget = targetGameId == GameCatalog.ID_ESCALAYER_REBOOT
        val isIxsealTarget = targetGameId == GameCatalog.ID_IXSEAL
        val isHarukaTarget = targetGameId == GameCatalog.ID_HARUKA
        val isTsumashiboriTarget = targetGameId == GameCatalog.ID_TSUMASHIBORI
        val isTsumamigui3Target = targetGameId == GameCatalog.ID_TSUMAMIGUI3
        val tempDir = File(storagePath, ".install_temp_$sessionGen")
        tempDir.deleteRecursively()
        try {
            tempDir.mkdirs()
            AppStorage.ensureNoMediaForStagingDirectory(appContext, tempDir)
            var currentStageDir = File(tempDir, "stage0")
            currentStageDir.mkdirs()
            AppStorage.ensureNoMediaForStagingDirectory(appContext, currentStageDir)
            ArchiveExtractor.extractUriToDirectory(
                context = context,
                uri = uri,
                destDir = currentStageDir,
                tempScratchParent = storagePath,
                shouldSkip = { rel ->
                    shouldSkipBaseInstallEntry(rel) ||
                        (isRance02Target && isBaseInstallBloatRelPath(rel, skipPatchSubdir = false)) ||
                        (isKichikuouTarget && isKichikuouBloatRelPath(rel)) ||
                        (isDaiakujiTarget && isDaiakujiBloatRelPath(rel, skipDDemo0Backup = false)) ||
                        (isEvenicle2Target && isEvenicle2BloatRelPath(rel)) ||
                        (isEscalayerRebootTarget && isEscalayerRebootBloatRelPath(rel, skipArchives = false)) ||
                        (isRance06Target && isRance06BloatRelPath(rel, skipPatchSubdir = false)) ||
                        (isGalzooTarget && isGalzooBloatRelPath(rel)) ||
                        (isIxsealTarget && isIxsealBloatRelPath(rel, skipPatchCnSubdir = false)) ||
                        (isHarukaTarget && isHarukaBloatRelPath(rel)) ||
                        (isTsumashiboriTarget && isTsumashiboriBloatRelPath(rel)) ||
                        (isTsumamigui3Target && isTsumamigui3BloatRelPath(rel))
                },
                throwInstallFailureOnNoSpace = true,
                checkCancelled = checkCancelled,
                onProgress = { totalBytes, entryPath ->
                    progressCallback(
                        context.getString(
                            R.string.import_extract_progress,
                            totalBytes / (1024L * 1024L),
                            entryPath
                        )
                    )
                }
            )

            var srcDir: File? = preferCnRootOverInstallData(findGameRootDir(currentStageDir, expectedAinName, targetGameId))
            var stage = 1
            var sawWrongGameFdi = false
            while (srcDir == null && stage <= 3) {
                checkCancelled()
                val discs = currentStageDir.walkTopDown()
                    .filter { it.isFile && Iso9660Extractor.isIsoOrMdfName(it.name) }
                    .sortedByDescending { it.length() }
                    .toList()
                val chosenDisc = discs.firstOrNull {
                    Iso9660Extractor.containsGameRoot(it, expectedAinName, targetGameId, checkCancelled)
                } ?: if (expectedAinName.isNullOrBlank() &&
                    (targetGameId.isNullOrBlank() || targetGameId.startsWith(GameCatalog.PREFIX_CUSTOM))
                ) {
                    discs.firstOrNull { Iso9660Extractor.containsGameRoot(it, null, null, checkCancelled) }
                } else {
                    null
                }
                if (chosenDisc == null && discs.any { Iso9660Extractor.containsGameRoot(it, null, null, checkCancelled) }) {
                    throw InstallFailureException(R.string.import_wrong_game)
                }

                if (chosenDisc != null) {
                    val nextDir = File(tempDir, "stage$stage")
                    nextDir.mkdirs()
                    AppStorage.ensureNoMediaForStagingDirectory(appContext, nextDir)
                    ArchiveExtractor.extractFileToDirectory(
                        archiveFile = chosenDisc,
                        destDir = nextDir,
                        shouldSkip = { rel ->
                            shouldSkipBaseInstallEntry(rel) ||
                                (isRance02Target && isBaseInstallBloatRelPath(rel, skipPatchSubdir = false)) ||
                                (isKichikuouTarget && isKichikuouBloatRelPath(rel)) ||
                                (isDaiakujiTarget && isDaiakujiBloatRelPath(rel, skipDDemo0Backup = false)) ||
                                (isEvenicle2Target && isEvenicle2BloatRelPath(rel)) ||
                                (isEscalayerRebootTarget && isEscalayerRebootBloatRelPath(rel, skipArchives = false)) ||
                                (isRance06Target && isRance06BloatRelPath(rel, skipPatchSubdir = false)) ||
                                (isGalzooTarget && isGalzooBloatRelPath(rel)) ||
                                (isIxsealTarget && isIxsealBloatRelPath(rel, skipPatchCnSubdir = false)) ||
                                (isHarukaTarget && isHarukaBloatRelPath(rel)) ||
                                (isTsumashiboriTarget && isTsumashiboriBloatRelPath(rel)) ||
                        (isTsumamigui3Target && isTsumamigui3BloatRelPath(rel))
                        },
                        throwInstallFailureOnNoSpace = true,
                        checkCancelled = checkCancelled,
                        onProgress = { totalBytes, entryPath ->
                            progressCallback(
                                context.getString(
                                    R.string.import_extract_progress,
                                    totalBytes / (1024L * 1024L),
                                    entryPath
                                )
                            )
                        }
                    )
                    // Delete extracted disc images immediately to reclaim space while preserving UpdateFiles
                    for (d in discs) d.delete()
                    currentStageDir.walkTopDown()
                        .filter { it.isFile && it.name.lowercase().endsWith(".mds") }
                        .forEach { it.delete() }
                    currentStageDir = nextDir
                    srcDir = preferCnRootOverInstallData(findGameRootDir(currentStageDir, expectedAinName, targetGameId))
                    stage++
                    continue
                }

                val fdis = currentStageDir.walkTopDown()
                    .filter { it.isFile && Pc98FloppyExtractor.isFdiName(it.name) }
                    .sortedByDescending { it.length() }
                    .toList()
                val chosenFdi = fdis.firstOrNull {
                    Pc98FloppyExtractor.containsGameRoot(it, expectedAinName, targetGameId, checkCancelled)
                } ?: if (expectedAinName.isNullOrBlank() &&
                    (targetGameId.isNullOrBlank() || targetGameId.startsWith(GameCatalog.PREFIX_CUSTOM))
                ) {
                    fdis.firstOrNull { Pc98FloppyExtractor.containsGameRoot(it, null, null, checkCancelled) }
                } else {
                    null
                }
                if (chosenFdi == null && fdis.any { Pc98FloppyExtractor.containsGameRoot(it, null, null, checkCancelled) }) {
                    sawWrongGameFdi = true
                }
                if (chosenFdi != null) {
                    val nextDir = File(tempDir, "stage$stage")
                    nextDir.mkdirs()
                    AppStorage.ensureNoMediaForStagingDirectory(appContext, nextDir)
                    ArchiveExtractor.extractFileToDirectory(
                        archiveFile = chosenFdi,
                        destDir = nextDir,
                        shouldSkip = { rel ->
                            shouldSkipBaseInstallEntry(rel)
                        },
                        throwInstallFailureOnNoSpace = true,
                        checkCancelled = checkCancelled,
                        onProgress = { totalBytes, entryPath ->
                            progressCallback(
                                context.getString(
                                    R.string.import_extract_progress,
                                    totalBytes / (1024L * 1024L),
                                    entryPath
                                )
                            )
                        }
                    )
                    srcDir = preferCnRootOverInstallData(findGameRootDir(nextDir, expectedAinName, targetGameId))
                    if (srcDir != null) {
                        val siblingFdis = fdis.filter {
                            it.parentFile?.canonicalPath == chosenFdi.parentFile?.canonicalPath &&
                                it.canonicalPath != chosenFdi.canonicalPath &&
                                !Pc98FloppyExtractor.containsGameRoot(it, null, null, checkCancelled)
                        }
                        for ((sibIdx, sib) in siblingFdis.withIndex()) {
                            checkCancelled()
                            val sibOut = File(tempDir, "stage${stage}_fdi_sib$sibIdx")
                            try {
                                sibOut.mkdirs()
                                AppStorage.ensureNoMediaForStagingDirectory(appContext, sibOut)
                                ArchiveExtractor.extractFileToDirectory(
                                    archiveFile = sib,
                                    destDir = sibOut,
                                    shouldSkip = { rel -> shouldSkipBaseInstallEntry(rel) },
                                    throwInstallFailureOnNoSpace = true,
                                    checkCancelled = checkCancelled
                                )
                                mergeSiblingFloppyAssets(sibOut, srcDir, checkCancelled)
                            } catch (e: InstallFailureException) {
                                throw e
                            } catch (e: CancellationException) {
                                throw e
                            } catch (_: Throwable) {
                            } finally {
                                sibOut.deleteRecursively()
                            }
                        }
                    }
                    for (f in fdis) f.delete()
                    currentStageDir = nextDir
                    stage++
                    continue
                }

                val archives = currentStageDir.walkTopDown()
                    .filter {
                        val rel = it.relativeTo(currentStageDir).path.replace('\\', '/')
                        it.isFile &&
                            ArchiveExtractor.isSupportedArchiveName(it.name) &&
                            !Pc98FloppyExtractor.isFdiName(it.name) &&
                            !shouldSkipBaseInstallEntry(it.name) &&
                            (!isRance02Target || !isBaseInstallBloatRelPath(rel, skipPatchSubdir = true)) &&
                            (!isDaiakujiTarget || !isDaiakujiBloatRelPath(rel, skipDDemo0Backup = false)) &&
                            (!isEscalayerRebootTarget || !isEscalayerRebootBloatRelPath(rel, skipArchives = false)) &&
                            (!isRance06Target || !isRance06BloatRelPath(rel, skipPatchSubdir = true)) &&
                            (!isGalzooTarget || !isGalzooBloatRelPath(rel)) &&
                            (!isIxsealTarget || !isIxsealBloatRelPath(rel, skipPatchCnSubdir = true)) &&
                            (!isHarukaTarget || !isHarukaBloatRelPath(rel)) &&
                            (!isTsumashiboriTarget || !isTsumashiboriBloatRelPath(rel)) &&
                            (!isTsumamigui3Target || !isTsumamigui3BloatRelPath(rel))
                    }
                    .sortedByDescending { it.length() }
                    .toList()
                val chosenArchive = archives.firstOrNull() ?: break
                val nextDir = File(tempDir, "stage$stage")
                nextDir.mkdirs()
                AppStorage.ensureNoMediaForStagingDirectory(appContext, nextDir)
                ArchiveExtractor.extractFileToDirectory(
                    archiveFile = chosenArchive,
                    destDir = nextDir,
                    shouldSkip = { rel ->
                        shouldSkipBaseInstallEntry(rel) ||
                            (isRance02Target && isBaseInstallBloatRelPath(rel, skipPatchSubdir = false)) ||
                            (isKichikuouTarget && isKichikuouBloatRelPath(rel)) ||
                            (isDaiakujiTarget && isDaiakujiBloatRelPath(rel, skipDDemo0Backup = false)) ||
                            (isEvenicle2Target && isEvenicle2BloatRelPath(rel)) ||
                            (isEscalayerRebootTarget && isEscalayerRebootBloatRelPath(rel, skipArchives = false)) ||
                            (isRance06Target && isRance06BloatRelPath(rel, skipPatchSubdir = false)) ||
                            (isGalzooTarget && isGalzooBloatRelPath(rel)) ||
                            (isIxsealTarget && isIxsealBloatRelPath(rel, skipPatchCnSubdir = false)) ||
                            (isHarukaTarget && isHarukaBloatRelPath(rel)) ||
                            (isTsumashiboriTarget && isTsumashiboriBloatRelPath(rel)) ||
                        (isTsumamigui3Target && isTsumamigui3BloatRelPath(rel))
                    },
                    throwInstallFailureOnNoSpace = true,
                    checkCancelled = checkCancelled,
                    onProgress = { totalBytes, entryPath ->
                        progressCallback(
                            context.getString(
                                R.string.import_extract_progress,
                                totalBytes / (1024L * 1024L),
                                entryPath
                            )
                        )
                    }
                )
                for (a in archives) a.delete()
                currentStageDir = nextDir
                srcDir = preferCnRootOverInstallData(findGameRootDir(currentStageDir, expectedAinName, targetGameId))
                stage++
            }

            if (srcDir == null) {
                if (sawWrongGameFdi) {
                    throw InstallFailureException(R.string.import_wrong_game)
                }
                val hasIni = tempDir.walkTopDown().any {
                    it.isFile && (GameCatalog.isSystem4LaunchIni(it.name) ||
                        it.name.equals("System39.ini", true))
                }
                throw InstallFailureException(if (hasIni) R.string.directory_no_game else R.string.zip_no_ini)
            }
            mergeSiblingMultiDiscDirs(tempDir, srcDir, checkCancelled)
            val srcFiles = srcDir.listFiles()?.filter { it.isFile }.orEmpty()
            val srcFileNames = srcFiles.map { it.name }
            val configuredBootScripts = System4BootEntry.bootConfigurations(srcDir).map { it.script }
            val ainFile = srcFiles.firstOrNull { GameCatalog.isSystem4AinFile(it.name) }
                ?: srcFiles.firstOrNull {
                    GameCatalog.isSystem4CodeFile(it.name, srcFileNames) { name ->
                        GameCatalog.readSmallRootFile(srcDir, name)
                    }
                }
                ?: configuredBootScripts.firstOrNull()
            val sys3Scenario = srcFiles.firstOrNull { GameCatalog.isSystem35Scenario(it.name) }
            val legacySystem3 = GameCatalog.isLegacySystem3GameFiles(srcFiles.map { it.name })
            if (ainFile == null && sys3Scenario == null && !legacySystem3) {
                throw InstallFailureException(R.string.directory_no_game)
            }
            overlayPatchUpdatesIfPresent(listOf(tempDir), srcDir, checkCancelled)
            if (legacySystem3) {
                Pc98FloppyExtractor.copyCompanionFontIfNeeded(listOf(tempDir), srcDir)
            }
            val isRance02 = isRance02Target ||
                GameCatalog.classifyDirectory(srcDir, srcDir.name) == GameCatalog.ID_RANCE02
            if (!legacySystem3) {
                mergeInstallSetData(listOf(tempDir, srcDir), srcDir, skipRance02Bloat = isRance02, checkCancelled = checkCancelled)
            }
            if (isGalzooTarget || GameCatalog.classifyGameRootDir(srcDir) == GameCatalog.ID_GALZOO) {
                mergeGalzooCompanionData(listOf(tempDir, srcDir), srcDir, checkCancelled = checkCancelled)
            }
            if (isIxsealTarget || GameCatalog.classifyDirectory(srcDir, srcDir.name) == GameCatalog.ID_IXSEAL) {
                overlayIxsealCnPatchIfPresent(listOf(tempDir), srcDir, checkCancelled)
            }
            if (!GameCatalog.validateImportedGameDir(srcDir, expectedAinName, targetGameId)) {
                throw InstallFailureException(R.string.import_wrong_game)
            }
            val classifiedId = GameCatalog.classifyDirectory(srcDir, srcDir.name)
            if (classifiedId == GameCatalog.ID_RANCE02 ||
                classifiedId == GameCatalog.ID_RANCE04 ||
                classifiedId == GameCatalog.ID_KICHIKUOU ||
                classifiedId == GameCatalog.ID_DAIAKUJI ||
                classifiedId == GameCatalog.ID_EVENICLE2 ||
                classifiedId == GameCatalog.ID_ESCALAYER_REBOOT ||
                classifiedId == GameCatalog.ID_RANCE06 ||
                classifiedId == GameCatalog.ID_GALZOO ||
                classifiedId == GameCatalog.ID_IXSEAL ||
                classifiedId == GameCatalog.ID_HARUKA ||
                classifiedId == GameCatalog.ID_TSUMASHIBORI ||
                classifiedId == GameCatalog.ID_TSUMAMIGUI3
            ) {
                pruneRedundantBaseBloat(srcDir)
            }
            val baseName = when {
                classifiedId == GameCatalog.ID_YAKATA2 -> "Yakata2"
                classifiedId == GameCatalog.ID_SDPSMARIA -> "SuperDpsMaria"
                classifiedId == GameCatalog.ID_GAKUENKING -> "GakuenKING"
                classifiedId == GameCatalog.ID_ONLYYOU -> "OnlyYou"
                classifiedId == GameCatalog.ID_AYUMI -> "AyumiChan"
                classifiedId == GameCatalog.ID_DPSALL -> "DpsAll"
                classifiedId == GameCatalog.ID_PROSTUDENTG -> "ProstudentG"
                classifiedId == GameCatalog.ID_YAKATA3 -> "Yakata3"
                legacySystem3 -> sanitizeDerivedGameDirName(
                    (GameCatalog.legacySystem3Title(srcDir) ?: srcDir.name).take(64),
                    fallback = "System3"
                )
                GameCatalog.isEscalayerGameDir(srcDir) -> "Escalayer"
                GameCatalog.isKichikuouGameDir(srcDir) -> "KichikuRance"
                GameCatalog.isDaiakujiGameDir(srcDir) -> "Daiakuji"
                ainFile != null && ainFile.name.equals("Evenicle2.ain", ignoreCase = true) -> "Evenicle2"
                ainFile != null && (
                    ainFile.name.equals("EscalayerReboot.ain", ignoreCase = true) ||
                        ainFile.name.equals("エスカレイヤー・リブート.ain", ignoreCase = true) ||
                        ainFile.name.equals("エスカレイヤーリブート.ain", ignoreCase = true)
                    ) -> "EscalayerReboot"
                classifiedId == GameCatalog.ID_IXSEAL -> "Ixseal"
                classifiedId == GameCatalog.ID_HARUKA -> "Haruka"
                classifiedId == GameCatalog.ID_TSUMASHIBORI -> "Tsumashibori"
                classifiedId == GameCatalog.ID_TSUMAMIGUI -> "Tsumamigui"
                classifiedId == GameCatalog.ID_TSUMAMIGUI3 -> "Tsumamigui3"
                classifiedId == GameCatalog.ID_DAIBANCHOU -> "Daibanchou"
                classifiedId == GameCatalog.ID_DAITEIKOKU -> "Daiteikoku"
                classifiedId == GameCatalog.ID_KAERUNYO -> "Kaerunyo"
                classifiedId == GameCatalog.ID_ATLACHNACHA -> "AtlachNacha"
                classifiedId == GameCatalog.ID_REISHIKI -> "Reishiki"
                classifiedId == GameCatalog.ID_HARUURARE -> "Haruurare"
                classifiedId == GameCatalog.ID_OKUSAMAJUN -> "OkusamaJun"
                classifiedId == GameCatalog.ID_OKUSAMANTR -> "OkusamaNtr"
                classifiedId == GameCatalog.ID_EVENICLE2RANCE -> "Evenicle2Rance"
                classifiedId == GameCatalog.ID_EVENICLEGAIDEN -> "EvenicleGaiden"
                classifiedId == GameCatalog.ID_WAIDONYO -> "Waidonyo"
                classifiedId == GameCatalog.ID_RANCE6AFTER -> "Rance6After"
                classifiedId == GameCatalog.ID_TOUSHIN3 -> "Toushin3"
                classifiedId == GameCatalog.ID_OYAKORANKAN -> "Oyakorankan"
                classifiedId == GameCatalog.ID_YORUGAKURU -> "Yorugakuru"
                classifiedId == GameCatalog.ID_RANCE1DIGEST -> "Rance1Digest"
                classifiedId == GameCatalog.ID_MAMAN -> "Maman"
                classifiedId == GameCatalog.ID_DIABOLIQUE -> "DiaboLiQuE"
                classifiedId == GameCatalog.ID_GAKUENKINGEX -> "GakuenKINGEx"
                classifiedId == GameCatalog.ID_OUDOUYUUSHA -> "OudouYuusha"
                classifiedId == GameCatalog.ID_TOUSHIN1 -> "Toushin1"
                classifiedId == GameCatalog.ID_TOUSHIN2 -> "Toushin2"
                classifiedId == GameCatalog.ID_DARCROWS -> "DARCROWS"
                classifiedId == GameCatalog.ID_IKUSAMIKO -> "IkusaMiko"
                classifiedId == GameCatalog.ID_SANBIKI -> "Sanbiki"
                classifiedId == GameCatalog.ID_PERSIOM -> "PERSIOM"
                classifiedId == GameCatalog.ID_SEEINAO -> "SeeInAO"
                classifiedId == GameCatalog.ID_HUSHABY -> "HushabyBaby"
                classifiedId == GameCatalog.ID_CIELCLAIRE -> "CielClaire"
                classifiedId == GameCatalog.ID_NIGHTDEMON -> "NightDemon"
                classifiedId == GameCatalog.ID_KATSUMI -> "Katsumi"
                classifiedId == GameCatalog.ID_DRSTOP -> "DrStop"
                classifiedId == GameCatalog.ID_KOREDPS -> "KoreDps"
                classifiedId == GameCatalog.ID_KAERUALICE -> "KaeruAlice"
                classifiedId == GameCatalog.ID_PROSTUDENTGOOD -> "ProstudentGood"
                classifiedId == GameCatalog.ID_PASTELCHIME -> "PastelChime"
                classifiedId == GameCatalog.ID_PASTELCHIME2 -> "PastelChime2"
                classifiedId == GameCatalog.ID_DALK -> "DALK"
                classifiedId == GameCatalog.ID_NINGENGARI -> "NingenGari"
                classifiedId == GameCatalog.ID_PASCHACPP -> "PaschaCpp"
                classifiedId == GameCatalog.ID_PASCHA3 -> "Pascha3"
                classifiedId == GameCatalog.ID_MAMATOTO -> "Mamatoto"
                classifiedId == GameCatalog.ID_ONLYYOURECROSS -> "OnlyYouReCross"
                classifiedId == GameCatalog.ID_MAMORIGAMI -> "Mamorigami"
                classifiedId == GameCatalog.ID_AMBIVALENZ -> "AmbivalenZ"
                classifiedId == GameCatalog.ID_FUNNYBEE -> "FunnyBee"
                classifiedId == GameCatalog.ID_TOUSHIN2SP -> "Toushin2Sp"
                classifiedId == GameCatalog.ID_MUGENHOUYOU -> "MugenHouyou"
                classifiedId == GameCatalog.ID_OTOMESENKI -> "OtomeSenki"
                classifiedId == GameCatalog.ID_GAKUENHYOURYUU -> "GakuenHyouryuu"
                classifiedId == GameCatalog.ID_MAIDNOSUSUME -> "MaidNoSusume"
                classifiedId == GameCatalog.ID_DALKGAIDEN -> "DalkGaiden"
                classifiedId == GameCatalog.ID_MAMANYONYO -> "Mamanyonyo"
                classifiedId == GameCatalog.ID_MAJONOSHOKUZAI -> "MajoNoShokuzai"
                classifiedId == GameCatalog.ID_SABOTEN -> "Saboten"
                classifiedId == GameCatalog.ID_DOUBLESENSEI -> "DoubleSensei"
                classifiedId == GameCatalog.ID_OJOUSAMA -> "Ojousama"
                classifiedId == GameCatalog.ID_EDORANZE -> "Edoranze"
                classifiedId == GameCatalog.ID_VANISH -> "Vanish"
                classifiedId == GameCatalog.ID_HOKENSHITSU -> "Hokenshitsu"
                classifiedId == GameCatalog.ID_KAMUNAGARA -> "Kamunagara"
                classifiedId == GameCatalog.ID_ERUMEIFLOWER -> "ErumeiFlower"
                classifiedId == GameCatalog.ID_ERUMEIWAKARE -> "ErumeiWakare"
                classifiedId == GameCatalog.ID_MANANA1 -> "Manana1"
                classifiedId == GameCatalog.ID_MANANA2 -> "Manana2"
                classifiedId == GameCatalog.ID_MANANA3 -> "Manana3"
                classifiedId == GameCatalog.ID_MANANA4 -> "Manana4"
                classifiedId == GameCatalog.ID_MANANA5 -> "Manana5"
                classifiedId == GameCatalog.ID_TSUMASAKURA -> "TsumaSakura"
                classifiedId == GameCatalog.ID_SHAMANSSANCTUARY -> "ShamansSanctuary"
                classifiedId == GameCatalog.ID_ALIVEZ -> "AliveZ"
                classifiedId == GameCatalog.ID_DUNGEONSDOLLS -> "DungeonsDolls"
                classifiedId == GameCatalog.ID_SUZUMIYA -> "Suzumiya"
                classifiedId == GameCatalog.ID_SHIMAIMA -> "Shimaima"
                classifiedId == GameCatalog.ID_DAIBANCHOUGAIDEN -> "DaibanchouGaiden"
                classifiedId == GameCatalog.ID_COSPLAYLEMON -> "CosplayLemon"
                classifiedId == GameCatalog.ID_WHIPHONEY -> "WhipHoney"
                classifiedId == GameCatalog.ID_ONIMUSU -> "Onimusu"
                classifiedId == GameCatalog.ID_PROGRX -> "ProGrx"
                classifiedId == GameCatalog.ID_DPSVERN -> "DpsVerN"
                classifiedId == GameCatalog.ID_SUKIIRONO -> "Sukiirono"
                classifiedId == GameCatalog.ID_GIRLS -> "Girls"
                classifiedId == GameCatalog.ID_DEBUT -> "Debut"
                classifiedId == GameCatalog.ID_HARUKAVSESCA -> "HarukaVsEsca"
                classifiedId == GameCatalog.ID_HARUKANINJA -> "HarukaNinja"
                classifiedId == GameCatalog.ID_MEGANE -> "Megane"
                classifiedId == GameCatalog.ID_RACHELSAKURA -> "RachelSakura"
                classifiedId == GameCatalog.ID_SABAKUNIKA -> "SabakuNika"
                classifiedId == GameCatalog.ID_VANISHPALM -> "VanishPalm"
                classifiedId == GameCatalog.ID_BLADEBRIDERS -> "BladeBriders"
                classifiedId == GameCatalog.ID_DORAPEKO -> "Dorapeko"
                classifiedId == GameCatalog.ID_HANIWAPETIT -> "HaniwaPetit"
                classifiedId == GameCatalog.ID_YAKATA456 -> "Yakata456"
                classifiedId == GameCatalog.ID_UMINIOCHITE -> "UmiNiOchite"
                classifiedId == GameCatalog.ID_GAKUENHYOURYUU2 -> "GakuenHyouryuu2"
                classifiedId == GameCatalog.ID_YOUSEI -> "Yousei"
                classifiedId == GameCatalog.ID_TOBIRA -> "Tobira"
                classifiedId == GameCatalog.ID_BUROBURO -> "Buroburo"
                classifiedId == GameCatalog.ID_KUDAKERO -> "Kudakero"
                classifiedId == GameCatalog.ID_LITTLEVAMPIRE -> "LittleVampire"
                classifiedId == GameCatalog.ID_INTRUDER -> "Intruder"
                classifiedId == GameCatalog.ID_CRESCENT -> "CrescentMoonGirl"
                classifiedId == GameCatalog.ID_TENGU -> "AbunaiTengu"
                classifiedId == GameCatalog.ID_DPS -> "DPS"
                classifiedId == GameCatalog.ID_YAKATA1 -> "Yakata1"
                classifiedId == GameCatalog.ID_SDPSTONO -> "SuperDpsTono"
                classifiedId == GameCatalog.ID_SDPSKAIZOKU -> "SuperDpsKaizoku"
                classifiedId == GameCatalog.ID_PROGOMAKE -> "ProstudentGOmake"
                classifiedId == GameCatalog.ID_AYUMIHINT -> "AyumiHint"
                classifiedId == GameCatalog.ID_AYUMILIVE -> "AyumiLive"
                classifiedId == GameCatalog.ID_NISENAGURI -> "NiseNaguri"
                classifiedId == GameCatalog.ID_CAROL -> "Carol"
                classifiedId == GameCatalog.ID_OTHELLOT -> "Othellot"
                classifiedId == GameCatalog.ID_MASQUERADE -> "Masquerade"
                classifiedId == GameCatalog.ID_DEKIRUKANA -> "Dekirukana"
                classifiedId == GameCatalog.ID_TATAKIKOROSHI -> "Tatakikoroshi"
                classifiedId == GameCatalog.ID_BALLOONPOP -> "BalloonPop"
                classifiedId == GameCatalog.ID_HIYOKO2 -> "Hiyoko2"
                classifiedId == GameCatalog.ID_SELFGAME -> "SelfGame"
                classifiedId == GameCatalog.ID_MOMOIROGUARDIAN -> "MomoiroGuardian"
                classifiedId == GameCatalog.ID_RANCE1CLASSIC -> "Rance1Classic"
                classifiedId == GameCatalog.ID_RANCE2CLASSIC -> "Rance2Classic"
                classifiedId == GameCatalog.ID_RANCE3CLASSIC -> "Rance3Classic"
                classifiedId == GameCatalog.ID_DPSSGFAHREN -> "DpsSgFahren"
                classifiedId == GameCatalog.ID_DPSSGKATEI -> "DpsSgKatei"
                classifiedId == GameCatalog.ID_DPSSGNOBUNAGA -> "DpsSgNobunaga"
                classifiedId == GameCatalog.ID_DPSSG2ANTIQUE -> "DpsSg2Antique"
                classifiedId == GameCatalog.ID_DPSSG2IKENAI -> "DpsSg2Ikenai"
                classifiedId == GameCatalog.ID_DPSSG2AKAI -> "DpsSg2Akai"
                classifiedId == GameCatalog.ID_DPSSG3RABBIT -> "DpsSg3Rabbit"
                classifiedId == GameCatalog.ID_DPSSG3SHINKON -> "DpsSg3Shinkon"
                classifiedId == GameCatalog.ID_DPSSG3SOTSUGYOU -> "DpsSg3Sotsugyou"
                classifiedId == GameCatalog.ID_FUKEI -> "FukeiSanVX"
                classifiedId == GameCatalog.ID_BUNKASAI -> "AbunaiBunkasai"
                classifiedId == GameCatalog.ID_NINGYO -> "NingyoTsutako"
                classifiedId == GameCatalog.ID_RANCE5D -> "Rance5D"
                classifiedId == GameCatalog.ID_RANCE06 -> "Rance06"
                classifiedId == GameCatalog.ID_GALZOO -> "GALZOO"
                ainFile != null -> sanitizeDerivedGameDirName(
                    ArchiveExtractor.repairSjisAsGbkMojibake(ainFile.nameWithoutExtension),
                    fallback = "Game"
                )
                sys3Scenario != null -> sanitizeDerivedGameDirName(
                    ArchiveExtractor.repairSjisAsGbkMojibake(sys3Scenario.nameWithoutExtension),
                    fallback = "System3"
                )
                else -> "Game"
            }
            var dstDir = File(storagePath, baseName)
            val reserved = AppStorage.privateGameNamesForInstall(appContext, storagePath)
            var i = 1
            while (dstDir.exists() || AppStorage.gameDirectoryKey(dstDir.name) in reserved) {
                dstDir = File(storagePath, "$baseName-${i++}")
            }
            if (!srcDir.renameTo(dstDir)) {
                throw IOException("Failed to move installed game: ${srcDir} -> ${dstDir}")
            }
            return dstDir
        } finally {
            deleteDirAsyncViaTrash(tempDir)
        }
    }

    private fun sanitizeDerivedGameDirName(raw: String, fallback: String = "Game"): String {
        val cleaned = raw
            .replace(Regex("[\\\\/:*?\"<>|\u0000]"), "_")
            .filter { it >= ' ' }
            .trim()
            .trimStart('.', ' ', '\t')
            .trimEnd(' ', '.')
        return if (cleaned.isEmpty() || cleaned == "." || cleaned == "..") fallback else cleaned
    }

    fun isUninstalling(item: Item): Boolean = uninstallingPaths.contains(item.path.absolutePath)

    /**
     * Deletes [item]'s directory on an IO thread and drops it from the list when done.
     * A game can be several GB, so this must not run on the main thread. Runs in the
     * process-wide cleanup scope so leaving or refreshing the screen doesn't strand a
     * half-deleted entry or resurface a ghost item.
     * Returns false (and does nothing) if the same game is already being deleted.
     */
    fun uninstallAsync(item: Item, onDone: (deleted: Boolean) -> Unit): Boolean {
        val key = item.path.absolutePath
        if (!uninstallingPaths.add(key)) return false
        if (item.isLinked) {
            // SAFETY: NEVER delete files on disk for externally linked games.
            backgroundCleanupScope.launch {
                val unlinkedKey = try {
                    withContext(Dispatchers.IO) {
                        val instanceKey = LinkedGameStorage.resolveSaveDirBaseName(appContext, item.path)
                        if (LinkedGameStorage.unlinkGamePath(appContext, item.path)) instanceKey else null
                    }
                } catch (t: Throwable) {
                    Log.w("GameList", "unlink failed: ${item.path}", t)
                    null
                } finally {
                    uninstallingPaths.remove(key)
                }
                if (unlinkedKey != null) {
                    System4BootEntry.clearSelectedEntry(appContext, item.path)
                    GameTextEncoding.clear(appContext, item.path)
                    GameUpscaling.clear(appContext, item.path)
                    items.removeAll { it.path.absolutePath == key }
                    removeItemSignature(key)
                    bumpDataVersion()
                }
                onDone(unlinkedKey != null)
            }
            return true
        }
        backgroundCleanupScope.launch {
            var deleted: Boolean
            try {
                val deletedKey = withContext(Dispatchers.IO) {
                    val instanceKey = LinkedGameStorage.resolveSaveDirBaseName(appContext, item.path)
                    item.path.deleteRecursively()
                    instanceKey.takeUnless { item.path.exists() }
                }
                deleted = deletedKey != null
                if (deletedKey != null) {
                    System4BootEntry.clearSelectedEntry(appContext, item.path)
                    GameTextEncoding.clear(appContext, item.path)
                    GameUpscaling.clear(appContext, item.path)
                    items.removeAll { it.path.absolutePath == key }
                    removeItemSignature(key)
                    bumpDataVersion()
                }
            } catch (t: Throwable) {
                Log.w("GameList", "uninstall failed: ${item.path}", t)
                deleted = false
            } finally {
                uninstallingPaths.remove(key)
            }
            onDone(deleted)
        }
        return true
    }

    private fun hasInstalledModDir(dir: File): Boolean = Item.detectInstalledMod(dir)

    fun hasInstalledMod(item: Item): Boolean {
        item.cachedHasMod?.let { return it }
        val detected = hasInstalledModDir(item.path)
        item.cachedHasMod = detected
        return detected
    }

    fun canRestoreVanilla(item: Item): Boolean = Item.canRestoreVanillaDir(item.path)

    private fun maybeRecordPreinstalledModMeta(gameDir: File, srcUri: Uri) {
        if (!OnlineInstaller.supportsCanonicalModSeriesDir(gameDir)) {
            return
        }
        if (!hasInstalledModDir(gameDir)) {
            return
        }
        if (!Item.canRestoreVanillaDir(gameDir)) {
            val marker = File(gameDir, Item.NON_VANILLA_BASELINE_MARKER)
            if (!marker.isFile) {
                try {
                    val tmp = File(gameDir, "${Item.NON_VANILLA_BASELINE_MARKER}.tmp")
                    tmp.outputStream().use { out ->
                        out.write("preinstalled-mod\n".toByteArray(Charsets.UTF_8))
                        out.flush()
                        out.fd.sync()
                    }
                    if (!tmp.renameTo(marker)) {
                        tmp.delete()
                    }
                } catch (t: Throwable) {
                    Log.w("GameList", "Failed to write non-vanilla baseline marker", t)
                }
            }
        }
        if (File(gameDir, InstalledModInfo.META_FILE_NAME).isFile) {
            return
        }
        val srcLabel = resolveUriDisplayName(srcUri)
        val inferred = OnlineInstaller.inferVersionFromFileName(
            fileName = srcLabel,
            isPatchHint = false,
            fallbackIniDir = gameDir
        )
        if (inferred != "MOD") {
            InstalledModInfo.write(
                gameDir,
                InstalledModInfo(
                    version = inferred,
                    baseVersion = inferred,
                    fileId = -1,
                    baseFileId = -1,
                    fileName = srcLabel,
                    uploadedAt = "",
                    source = "preinstalled",
                    installedAtMs = System.currentTimeMillis(),
                    group = OnlineInstaller.inferModGroup(srcLabel, gameDir)
                )
            )
        }
    }

    fun getInstalledModInfo(item: Item): InstalledModInfo? {
        if (item.cachedModInfoResolved) return item.cachedModInfo
        val info = InstalledModInfo.readOrInfer(item.path)
        item.cachedModInfo = info
        item.cachedModInfoResolved = true
        return info
    }

    fun refreshItemMetadata(item: Item) {
        refreshTargetItemInList(item)
    }

    fun restoreMod(item: Item): Boolean {
        if (installState is InstallState.Installing || installJob?.isActive == true ||
            retiringBarrierJob?.isActive == true || isRestoringMod
        ) return false
        if (!canRestoreVanilla(item)) return false
        if (item.isLinked && !LinkedGameStorage.isDirectoryWritable(item.path)) return false
        isRestoringMod = true
        return try {
            restoreVanillaFromMod(item.path)
            refreshTargetItemInList(item)
            true
        } catch (e: Exception) {
            Log.e("GameList", "Failed to restore vanilla game", e)
            false
        } finally {
            isRestoringMod = false
        }
    }

    fun launchRestoreMod(item: Item, onDone: (Boolean) -> Unit): Boolean {
        if (installState is InstallState.Installing || installJob?.isActive == true ||
            retiringBarrierJob?.isActive == true || isRestoringMod
        ) {
            return false
        }
        if (!canRestoreVanilla(item)) {
            return false
        }
        isRestoringMod = true
        backgroundCleanupScope.launch {
            val ok = try {
                val writable = withContext(Dispatchers.IO) {
                    if (item.isLinked && !LinkedGameStorage.isDirectoryWritable(item.path)) {
                        false
                    } else {
                        restoreVanillaFromMod(item.path)
                        true
                    }
                }
                if (writable) {
                    refreshTargetItemInList(item)
                }
                writable
            } catch (e: Throwable) {
                Log.e("GameList", "Failed to restore vanilla game", e)
                false
            } finally {
                isRestoringMod = false
            }
            onDone(ok)
        }
        return true
    }

    fun installModDirectory(targetItem: Item, uri: Uri) {
        if (installState is InstallState.Installing || installJob?.isActive == true) return
        val gameId = GameCatalog.classifyItem(targetItem)
        val descriptor = GameCatalog.descriptorFor(context, gameId)
        val isCnPatch = descriptor.isCnPatch
        val supportsOnlineMod = descriptor.supportsOnlineMod
        val useSeriesModLogic = supportsOnlineMod && !isCnPatch
        val overlayKind = if (isCnPatch) InstalledModInfo.KIND_CN_PATCH else InstalledModInfo.KIND_MOD
        val prevBarrier = retiringBarrierJob
        val (sessionGen, abortHandle) = beginInstallSession(
            notifTitle = context.getString(if (isCnPatch) R.string.notif_title_local_cn_patch else R.string.notif_title_local_mod),
            initialProgress = null,
            cancellable = true,
            resumable = false,
            targetGamePath = targetItem.path.path,
            targetGameId = gameId
        )
        installJob = scope.launch {
            val storage = writableStagingRootFor(targetItem)
            var staging: File? = null
            try {
                withContext(Dispatchers.IO) {
                    try {
                        prevBarrier?.join()
                    } catch (_: Throwable) {
                    }
                    if (targetItem.isLinked && !LinkedGameStorage.isDirectoryWritable(targetItem.path)) {
                        throw InstallFailureException(R.string.linked_path_read_only_error)
                    }
                    val myJob = kotlin.coroutines.coroutineContext[Job]
                    val checkCancelled = {
                        if (abortHandle.isAborted || myJob?.isActive == false) {
                            throw CancellationException()
                        }
                    }
                    checkCancelled()
                    val prevInfo = InstalledModInfo.readOrInfer(targetItem.path)
                    val srcLabel = resolveUriDisplayName(uri)
                    if (useSeriesModLogic && Item.detectInstalledMod(targetItem.path) &&
                        !Item.canRestoreVanillaDir(targetItem.path)
                    ) {
                        val existingGroup = prevInfo?.group.orEmpty()
                            .ifBlank { OnlineInstaller.inferModGroup("", targetItem.path) }
                        val incomingGroup = OnlineInstaller.inferModGroup(srcLabel, null)
                        if (OnlineInstaller.groupsConflict(incomingGroup, existingGroup)) {
                            throw InstallFailureException(R.string.uninstall_mod_no_backup_msg)
                        }
                    }
                    staging = NativeGameImport.copyModTree(context, uri, storage) { progress ->
                        checkCancelled()
                        withContext(Dispatchers.Main) {
                            if (!abortHandle.isAborted && myJob?.isActive == true) {
                                setInstallProgress(sessionGen, progress, cancellable = true, resumable = false)
                            }
                        }
                    }
                    checkCancelled()
                    val applyTitle = context.getString(
                        if (isCnPatch) R.string.notif_title_local_cn_patch else R.string.notif_title_local_mod
                    )
                    withContext(Dispatchers.Main) {
                        checkCancelled()
                        setInstallProgress(
                            sessionGen,
                            applyTitle,
                            permille = null,
                            cancellable = false,
                            resumable = false
                        )
                    }
                    val mainHandler = Handler(Looper.getMainLooper())
                    val wasFull = applyModStagingToGameDir(
                        stagingDir = staging!!,
                        targetDir = targetItem.path,
                        cleanReplaceIfStandalone = true,
                        isCnPatch = isCnPatch,
                        allowEvenicle2IncrementalDetect = true,
                        checkCancelled = checkCancelled,
                        onProgress = { doneFiles, totalFiles, currentName ->
                            val pct = if (totalFiles > 0) ((doneFiles * 1000L) / totalFiles).toInt().coerceIn(0, 1000) else null
                            val msg = "${doneFiles}/${totalFiles} · $currentName"
                            mainHandler.post {
                                if (myJob?.isActive == true) {
                                    setInstallProgress(
                                        sessionGen,
                                        msg,
                                        pct,
                                        cancellable = false,
                                        resumable = false
                                    )
                                }
                            }
                        }
                    )
                    val inferredVer = OnlineInstaller.inferLocalOverlayVersion(
                        fileName = srcLabel,
                        isPatchHint = !wasFull,
                        fallbackIniDir = if ((wasFull && useSeriesModLogic) || isCnPatch) targetItem.path else null,
                        isCnPatch = isCnPatch,
                        supportsOnlineMod = supportsOnlineMod
                    )
                    val inferredGroup = if (!useSeriesModLogic) {
                        ""
                    } else {
                        OnlineInstaller.inferModGroup(srcLabel, targetItem.path)
                            .ifEmpty { if (wasFull) "" else prevInfo?.group.orEmpty() }
                    }
                    InstalledModInfo.write(
                        targetItem.path,
                        InstalledModInfo(
                            version = inferredVer,
                            baseVersion = if (wasFull || isCnPatch) inferredVer else prevInfo?.baseVersion,
                            fileId = -1,
                            baseFileId = if (wasFull || isCnPatch) -1 else (prevInfo?.baseFileId ?: -1),
                            fileName = srcLabel,
                            uploadedAt = "",
                            source = "local",
                            installedAtMs = System.currentTimeMillis(),
                            kind = overlayKind,
                            group = inferredGroup
                        )
                    )
                    if (!targetItem.isLinked) {
                        AppStorage.ensureNoMediaForGameDirectory(appContext, targetItem.path)
                    }
                }
                refreshTargetItemInList(targetItem)
                setInstallSucceeded(sessionGen)
            } catch (_: CancellationException) {
                setInstallCancelled(sessionGen, wasPaused = false)
            } catch (e: InstallFailureException) {
                setInstallFailed(sessionGen, e.msgId)
            } catch (e: Exception) {
                Log.e("GameList", "Failed to install MOD from directory", e)
                setInstallFailed(sessionGen, if (isCnPatch) R.string.cn_patch_install_error else R.string.mod_install_error)
            } finally {
                deleteDirAsyncViaTrash(staging)
            }
        }
    }

    fun installModArchive(targetItem: Item, uri: Uri) {
        if (installState is InstallState.Installing || installJob?.isActive == true) return
        val gameId = GameCatalog.classifyItem(targetItem)
        val descriptor = GameCatalog.descriptorFor(context, gameId)
        val isCnPatch = descriptor.isCnPatch
        val supportsOnlineMod = descriptor.supportsOnlineMod
        val useSeriesModLogic = supportsOnlineMod && !isCnPatch
        val overlayKind = if (isCnPatch) InstalledModInfo.KIND_CN_PATCH else InstalledModInfo.KIND_MOD
        val prevBarrier = retiringBarrierJob
        val (sessionGen, abortHandle) = beginInstallSession(
            notifTitle = context.getString(if (isCnPatch) R.string.notif_title_local_cn_patch else R.string.notif_title_local_mod),
            initialProgress = null,
            cancellable = true,
            resumable = false,
            targetGamePath = targetItem.path.path,
            targetGameId = gameId
        )
        val mainHandler = Handler(Looper.getMainLooper())
        installJob = scope.launch {
            val storagePath = writableStagingRootFor(targetItem)
            val tempDir = File(storagePath, ".mod_install_temp_$sessionGen")
            try {
                withContext(Dispatchers.IO) {
                    try {
                        prevBarrier?.join()
                    } catch (_: Throwable) {
                    }
                    if (targetItem.isLinked && !LinkedGameStorage.isDirectoryWritable(targetItem.path)) {
                        throw InstallFailureException(R.string.linked_path_read_only_error)
                    }
                    val myJob = kotlin.coroutines.coroutineContext[Job]
                    val checkCancelled = {
                        if (abortHandle.isAborted || myJob?.isActive == false) {
                            throw CancellationException()
                        }
                    }
                    checkCancelled()
                    val prevInfo = InstalledModInfo.readOrInfer(targetItem.path)
                    val srcLabel = resolveUriDisplayName(uri)
                    if (useSeriesModLogic && Item.detectInstalledMod(targetItem.path) &&
                        !Item.canRestoreVanillaDir(targetItem.path)
                    ) {
                        val existingGroup = prevInfo?.group.orEmpty()
                            .ifBlank { OnlineInstaller.inferModGroup("", targetItem.path) }
                        val incomingGroup = OnlineInstaller.inferModGroup(srcLabel, null)
                        if (OnlineInstaller.groupsConflict(incomingGroup, existingGroup)) {
                            throw InstallFailureException(R.string.uninstall_mod_no_backup_msg)
                        }
                    }
                    tempDir.deleteRecursively()
                    tempDir.mkdirs()
                    AppStorage.ensureNoMediaForStagingDirectory(appContext, tempDir)
                    ArchiveExtractor.extractUriToDirectory(
                        context = context,
                        uri = uri,
                        destDir = tempDir,
                        tempScratchParent = storagePath,
                        shouldSkip = { rel -> NativeGameImport.skip(rel) },
                        throwInstallFailureOnNoSpace = true,
                        checkCancelled = checkCancelled,
                        onProgress = { totalBytes, entryPath ->
                            val msg = context.getString(
                                R.string.import_extract_progress,
                                totalBytes / (1024L * 1024L),
                                entryPath
                            )
                            mainHandler.post {
                                if (!abortHandle.isAborted && myJob?.isActive == true) {
                                    setInstallProgress(sessionGen, msg, cancellable = true, resumable = false)
                                }
                            }
                        }
                    )
                    checkCancelled()
                    val applyTitle = context.getString(
                        if (isCnPatch) R.string.notif_title_local_cn_patch else R.string.notif_title_local_mod
                    )
                    withContext(Dispatchers.Main) {
                        mainHandler.removeCallbacksAndMessages(null)
                        checkCancelled()
                        setInstallProgress(
                            sessionGen,
                            applyTitle,
                            permille = null,
                            cancellable = false,
                            resumable = false
                        )
                    }
                    val wasFull = applyModStagingToGameDir(
                        stagingDir = tempDir,
                        targetDir = targetItem.path,
                        cleanReplaceIfStandalone = true,
                        isCnPatch = isCnPatch,
                        allowEvenicle2IncrementalDetect = true,
                        checkCancelled = checkCancelled,
                        onProgress = { doneFiles, totalFiles, currentName ->
                            val pct = if (totalFiles > 0) ((doneFiles * 1000L) / totalFiles).toInt().coerceIn(0, 1000) else null
                            val msg = "${doneFiles}/${totalFiles} · $currentName"
                            mainHandler.post {
                                if (myJob?.isActive == true) {
                                    setInstallProgress(
                                        sessionGen,
                                        msg,
                                        pct,
                                        cancellable = false,
                                        resumable = false
                                    )
                                }
                            }
                        }
                    )
                    val inferredVer = OnlineInstaller.inferLocalOverlayVersion(
                        fileName = srcLabel,
                        isPatchHint = !wasFull,
                        fallbackIniDir = if ((wasFull && useSeriesModLogic) || isCnPatch) targetItem.path else null,
                        isCnPatch = isCnPatch,
                        supportsOnlineMod = supportsOnlineMod
                    )
                    val inferredGroup = if (!useSeriesModLogic) {
                        ""
                    } else {
                        OnlineInstaller.inferModGroup(srcLabel, targetItem.path)
                            .ifEmpty { if (wasFull) "" else prevInfo?.group.orEmpty() }
                    }
                    InstalledModInfo.write(
                        targetItem.path,
                        InstalledModInfo(
                            version = inferredVer,
                            baseVersion = if (wasFull || isCnPatch) inferredVer else prevInfo?.baseVersion,
                            fileId = -1,
                            baseFileId = if (wasFull || isCnPatch) -1 else (prevInfo?.baseFileId ?: -1),
                            fileName = srcLabel,
                            uploadedAt = "",
                            source = "local",
                            installedAtMs = System.currentTimeMillis(),
                            kind = overlayKind,
                            group = inferredGroup
                        )
                    )
                    if (!targetItem.isLinked) {
                        AppStorage.ensureNoMediaForGameDirectory(appContext, targetItem.path)
                    }
                }
                refreshTargetItemInList(targetItem)
                setInstallSucceeded(sessionGen)
            } catch (_: CancellationException) {
                setInstallCancelled(sessionGen, wasPaused = false)
            } catch (e: InstallFailureException) {
                setInstallFailed(sessionGen, e.msgId)
            } catch (e: Exception) {
                Log.e("GameList", "Failed to install MOD from archive", e)
                setInstallFailed(sessionGen, if (isCnPatch) R.string.cn_patch_install_error else R.string.mod_install_error)
            } finally {
                deleteDirAsyncViaTrash(tempDir)
            }
        }
    }

    fun installOnlineModPlan(
        targetItem: Item,
        steps: List<ModReleaseEntry>,
        fromModManager: Boolean = true
    ) {
        if (steps.isEmpty() || installState is InstallState.Installing || installJob?.isActive == true) return
        val gameId = GameCatalog.classifyItem(targetItem)
        val isCnPatch = GameCatalog.descriptorFor(context, gameId).isCnPatch
        val overlayKind = if (isCnPatch) InstalledModInfo.KIND_CN_PATCH else InstalledModInfo.KIND_MOD
        val firstLabel = if (steps.size > 1) {
            "[1/${steps.size}] ${steps[0].version}"
        } else {
            steps[0].version
        }
        val targetVer = steps.last().version
        val targetGroup = steps.last().group
        val notifLabel = if (targetGroup.isNotBlank()) {
            "$targetGroup · $targetVer"
        } else {
            targetVer
        }
        val storagePath = writableStagingRootFor(targetItem)
        val prevBarrier = retiringBarrierJob
        val (sessionGen, abortHandle) = beginInstallSession(
            notifTitle = context.getString(
                if (isCnPatch) R.string.notif_title_cn_patch_online else R.string.notif_title_mod_online,
                notifLabel
            ),
            initialProgress = context.getString(R.string.online_mod_starting_download, firstLabel),
            initialPermille = 0,
            cancellable = true,
            resumable = true,
            targetGamePath = targetItem.path.path,
            notifModManagerPath = if (fromModManager) targetItem.path.path else null,
            targetGameId = gameId,
            evictPartialOnCancel = {
                OnlineInstaller.evictModCacheToTrash(storagePath, steps)
            }
        )
        val mainHandler = Handler(Looper.getMainLooper())
        installJob = scope.launch {
            val tempDir = File(storagePath, ".mod_online_extract_temp_$sessionGen")
            var completedCount = 0
            try {
                withContext(Dispatchers.IO) {
                    try {
                        prevBarrier?.join()
                    } catch (_: Throwable) {
                    }
                    if (targetItem.isLinked && !LinkedGameStorage.isDirectoryWritable(targetItem.path)) {
                        throw InstallFailureException(R.string.linked_path_read_only_error)
                    }
                    val myJob = kotlin.coroutines.coroutineContext[Job]
                    val checkCancelled = {
                        if (abortHandle.isAborted || myJob?.isActive == false) {
                            throw CancellationException()
                        }
                    }
                    for ((idx, release) in steps.withIndex()) {
                        val stepPrefix = if (steps.size > 1) "[${idx + 1}/${steps.size}] " else ""
                        val req = ModDownloadRequest(
                            url = release.downloadUrl,
                            fileName = release.fileName,
                            contentLength = release.expectedSize,
                            expectedSha256 = release.expectedSha256
                        )
                        OnlineInstaller.downloadAndExtractMod(
                            context = context,
                            req = req,
                            storagePath = storagePath,
                            tempExtractDir = tempDir,
                            stepPrefix = stepPrefix,
                            releaseLabel = release.version,
                            abortHandle = abortHandle,
                            checkCancelled = checkCancelled,
                            onProgress = { update ->
                                mainHandler.post {
                                    if (!abortHandle.isAborted && myJob?.isActive == true) {
                                        setInstallProgress(
                                            sessionGen,
                                            update.text,
                                            update.permille,
                                            cancellable = true,
                                            resumable = true
                                        )
                                    }
                                }
                            },
                            applyStaging = { staging ->
                                checkCancelled()
                                val prevInfo = InstalledModInfo.readOrInfer(targetItem.path)
                                if (!isCnPatch && Item.detectInstalledMod(targetItem.path) &&
                                    !Item.canRestoreVanillaDir(targetItem.path)
                                ) {
                                    val existingGroup = prevInfo?.group.orEmpty()
                                        .ifBlank { OnlineInstaller.inferModGroup("", targetItem.path) }
                                    if (OnlineInstaller.groupsConflict(release.group, existingGroup)) {
                                        throw InstallFailureException(R.string.uninstall_mod_no_backup_msg)
                                    }
                                }
                                val applyTitle = stepPrefix + context.getString(
                                    if (isCnPatch) R.string.notif_title_cn_patch_online else R.string.notif_title_mod_online,
                                    release.version
                                )
                                withContext(Dispatchers.Main) {
                                    mainHandler.removeCallbacksAndMessages(null)
                                    checkCancelled()
                                    setInstallProgress(
                                        sessionGen,
                                        applyTitle,
                                        permille = null,
                                        cancellable = false,
                                        resumable = false
                                    )
                                }
                                val wasFull = applyModStagingToGameDir(
                                    stagingDir = staging,
                                    targetDir = targetItem.path,
                                    cleanReplaceIfStandalone = !release.isPatch,
                                    isCnPatch = isCnPatch,
                                    checkCancelled = checkCancelled,
                                    onProgress = { doneFiles, totalFiles, currentName ->
                                        val pct = if (totalFiles > 0) ((doneFiles * 1000L) / totalFiles).toInt().coerceIn(0, 1000) else null
                                        val msg = stepPrefix + "${doneFiles}/${totalFiles} · $currentName"
                                        mainHandler.post {
                                            if (myJob?.isActive == true) {
                                                setInstallProgress(
                                                    sessionGen,
                                                    msg,
                                                    pct,
                                                    cancellable = false,
                                                    resumable = false
                                                )
                                            }
                                        }
                                    }
                                )
                                val baseVer = if (!release.isPatch || wasFull) {
                                    release.version
                                } else {
                                    release.baseVersion ?: prevInfo?.baseVersion
                                }
                                val baseFid = if (!release.isPatch || wasFull) {
                                    release.fileId
                                } else {
                                    release.baseFileId ?: prevInfo?.baseFileId ?: -1
                                }
                                val resolvedGroup = release.group.ifBlank {
                                    if (!release.isPatch || wasFull) "" else prevInfo?.group.orEmpty()
                                }
                                InstalledModInfo.write(
                                    targetItem.path,
                                    InstalledModInfo(
                                        version = release.version,
                                        baseVersion = baseVer,
                                        fileId = release.fileId,
                                        baseFileId = baseFid,
                                        fileName = release.fileName,
                                        uploadedAt = release.uploadedAt,
                                        source = "online",
                                        installedAtMs = System.currentTimeMillis(),
                                        kind = overlayKind,
                                        group = resolvedGroup
                                    )
                                )
                                if (!targetItem.isLinked) {
                                    AppStorage.ensureNoMediaForGameDirectory(appContext, targetItem.path)
                                }
                            }
                        )
                        completedCount++
                        withContext(Dispatchers.Main) {
                            refreshTargetItemInList(targetItem)
                        }
                    }
                }
                refreshTargetItemInList(targetItem)
                setInstallSucceeded(sessionGen)
            } catch (_: CancellationException) {
                val discard = cancelDiscardPartial
                if (discard && sessionGen == activeSessionGen) {
                    val trashed = OnlineInstaller.evictModCacheToTrash(storagePath, steps)
                    if (trashed.isNotEmpty()) {
                        scope.launch(Dispatchers.IO) {
                            for (t in trashed) {
                                try {
                                    t.deleteRecursively()
                                } catch (_: Throwable) {
                                }
                            }
                        }
                    }
                }
                if (completedCount > 0) refreshTargetItemInList(targetItem)
                setInstallCancelled(sessionGen, wasPaused = !discard)
            } catch (e: InstallFailureException) {
                if (completedCount > 0) refreshTargetItemInList(targetItem)
                setInstallFailed(sessionGen, e.msgId)
            } catch (e: Exception) {
                if (completedCount > 0) refreshTargetItemInList(targetItem)
                Log.e("GameList", "Failed to download and install online MOD plan", e)
                setInstallFailed(sessionGen, R.string.online_mod_download_error)
            } finally {
                deleteDirAsyncViaTrash(tempDir)
            }
        }
    }

    private fun refreshTargetItemInList(targetItem: Item) {
        targetItem.invalidateMetadataCache()
        val idx = items.indexOfFirst { it.path == targetItem.path }
        if (idx >= 0) {
            val refreshed = Item.fromDirectory(targetItem.path, targetItem.homedir, context, isLinked = targetItem.isLinked)
            items[idx] = refreshed
            recordItemSignature(refreshed)
            bumpDataVersion()
        }
    }

    private fun resolveUriDisplayName(uri: Uri): String {
        try {
            context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
                if (c.moveToFirst()) {
                    val idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    if (idx >= 0) {
                        val name = c.getString(idx)?.trim()
                        if (!name.isNullOrEmpty()) return name
                    }
                }
            }
        } catch (_: Throwable) {
        }
        return uri.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':')?.trim()
            ?.takeIf { it.isNotEmpty() } ?: "MOD"
    }

    private fun restoreVanillaFromMod(targetDir: File) {
        restoreVanillaFromModDir(targetDir)
    }

    private fun applyModStagingToGameDir(
        stagingDir: File,
        targetDir: File,
        cleanReplaceIfStandalone: Boolean = true,
        isCnPatch: Boolean = false,
        allowEvenicle2IncrementalDetect: Boolean = false,
        checkCancelled: (() -> Unit)? = null,
        onProgress: ((doneFiles: Int, totalFiles: Int, currentName: String) -> Unit)? = null
    ): Boolean = applyModStagingToGameDirInternal(
        stagingDir = stagingDir,
        targetDir = targetDir,
        cleanReplaceIfStandalone = cleanReplaceIfStandalone,
        isCnPatch = isCnPatch,
        allowEvenicle2IncrementalDetect = allowEvenicle2IncrementalDetect,
        checkCancelled = checkCancelled,
        onProgress = onProgress
    )
}

private val MOD_ASSET_EXTENSIONS = setOf(
    "ain", "afa", "ex", "ald", "alk", "alm", "bgi", "wai", "fnl",
    "dat", "cg", "sco", "chs", "tbl", "kld", "s3l", "gr", "hel",
    "inc", "dgn", "lin", "mai", "flat", "qnt", "pms", "vsp", "ajp",
    "dcf", "ttf", "otf", "ttc", "fnt", "wav", "ogg", "mp3", "mid",
    "midi", "mpg", "mp4", "koe", "aog", "act", "pat", "xsys35rc", "xsys4rc"
)

private val MOD_ASSET_KNOWN_FILES = setOf(
    "alicestart.ini",
    "alicestart2.ini",
    "system40.ini",
    "system39.ini",
    "system3.ini",
    "asratest.ini",
    "uif_config.json",
    "font.bmp",
    ".xsys35rc",
    ".xsys4rc"
)

private val EXCLUDED_MOD_SAVE_DAT_FILES = setOf(
    "psleep.dat",
    "msgskip.dat",
    "keyfile.dat",
    "key0104.dat"
)

private val KNOWN_MOD_ASSET_SUBDIRS = setOf(
    "data", "nspic", "nspicdsr", "mai", "bgm", "cg", "movie", "music",
    "voice", "sound", "script", "font", "fonts", "pic", "graph", "se",
    "midi", "wav", "ogg", "flat", "resource", "resources", "system"
)

private fun isModEngineRcName(name: String): Boolean =
    name.equals(".xsys35rc", ignoreCase = true) || name.equals(".xsys4rc", ignoreCase = true)

private fun isIgnoredModDir(dir: File): Boolean {
    val name = dir.name
    return name.startsWith(".") ||
        name.equals("__MACOSX", ignoreCase = true) ||
        name.equals("android-port", ignoreCase = true) ||
        name.equals("SaveData", ignoreCase = true) ||
        name.equals("DirectX", ignoreCase = true)
}

private fun isModPathSkipped(relPath: String): Boolean {
    if (relPath.isEmpty() || relPath.contains("..")) return true
    val lower = relPath.lowercase(Locale.ROOT)
    if (lower.endsWith(".vanilla.bak") || lower.endsWith(".vanilla.bak.tmp")) return true
    if (relPath.split('/').any { it.equals("__MACOSX", ignoreCase = true) }) return true
    return NativeGameImport.skip(relPath)
}

private fun isModAssetFile(file: File): Boolean {
    if (!file.isFile) return false
    val lower = file.name.lowercase(Locale.ROOT)
    if (lower in MOD_ASSET_KNOWN_FILES) return true
    if (lower.startsWith(".")) return false
    if (lower in EXCLUDED_MOD_SAVE_DAT_FILES ||
        (lower.startsWith("asleep") && lower.endsWith(".dat"))
    ) {
        return false
    }
    val ext = file.extension.lowercase(Locale.ROOT)
    return ext in MOD_ASSET_EXTENSIONS
}

private fun isEligibleModFile(
    file: File,
    relPathFromRoot: String,
    targetDir: File?,
    allowTargetExistingFallback: Boolean = true
): Boolean {
    if (!file.isFile) return false
    if (isModPathSkipped(relPathFromRoot)) return false
    if (isModAssetFile(file)) return true
    if (allowTargetExistingFallback && targetDir != null && targetDir.isDirectory) {
        val dest = resolveCaseInsensitiveDest(targetDir, relPathFromRoot)
        if (dest.isFile) return true
    }
    return false
}

private fun isProtectedModAssetSubdir(dir: File, targetDir: File?): Boolean {
    val name = dir.name
    if (name.lowercase(Locale.ROOT) in KNOWN_MOD_ASSET_SUBDIRS) return true
    if (targetDir == null || !targetDir.isDirectory) return false
    if (File(targetDir, name).isDirectory) return true
    val targetChildren = targetDir.listFiles() ?: return false
    if (targetChildren.any { it.isDirectory && it.name.equals(name, ignoreCase = true) }) {
        return true
    }
    if (name.any { it.code >= 0x80 }) {
        val repaired = ArchiveExtractor.repairSjisAsGbkMojibake(name)
        if (targetChildren.any {
                it.isDirectory && it.name.any { ch -> ch.code >= 0x80 } &&
                    ArchiveExtractor.repairSjisAsGbkMojibake(it.name).equals(repaired, ignoreCase = true)
            }
        ) {
            return true
        }
    }
    return false
}

private fun subtreeContainsEligibleModFiles(
    subtreeDir: File,
    relRoot: File,
    targetDir: File?,
    allowTargetExistingFallback: Boolean = true
): Boolean {
    return subtreeDir.walkTopDown()
        .onEnter { d -> d == subtreeDir || !isIgnoredModDir(d) }
        .any { f ->
            f.isFile && isEligibleModFile(
                f,
                f.relativeTo(relRoot).path.replace('\\', '/'),
                targetDir,
                allowTargetExistingFallback
            )
        }
}

private fun childDirContainsEligibleModFiles(
    childDir: File,
    parentDir: File,
    targetDir: File?,
    allowTargetExistingFallback: Boolean = true
): Boolean {
    if (subtreeContainsEligibleModFiles(childDir, parentDir, targetDir, allowTargetExistingFallback)) {
        return true
    }
    if (!isProtectedModAssetSubdir(childDir, targetDir)) {
        if (subtreeContainsEligibleModFiles(childDir, childDir, targetDir, allowTargetExistingFallback)) {
            return true
        }
        val nestedDirs = childDir.listFiles()
            ?.filter { it.isDirectory && !isIgnoredModDir(it) }
            .orEmpty()
        if (nestedDirs.size == 1 && !isProtectedModAssetSubdir(nestedDirs[0], targetDir)) {
            return childDirContainsEligibleModFiles(
                nestedDirs[0],
                childDir,
                targetDir,
                allowTargetExistingFallback
            )
        }
    }
    return false
}

private fun isStandaloneFullModDir(modRoot: File): Boolean {
    val topFiles = modRoot.listFiles()?.filter { it.isFile } ?: return false
    val hasAin = topFiles.any { it.name.endsWith(".ain", ignoreCase = true) }
    val hasRibuluo = topFiles.any { it.name.equals("Rance10MODCG.afa", ignoreCase = true) } &&
        topFiles.any { it.name.equals("Rance10ModFlat.afa", ignoreCase = true) }
    val hasBfyy = topFiles.any {
        it.name.startsWith("Rance10CGBFYY", ignoreCase = true) && it.name.endsWith(".afa", ignoreCase = true)
    } && topFiles.any {
        it.name.equals("Rance10FlatBFYY.afa", ignoreCase = true)
    }
    val hasDaiSengoku = topFiles.any {
        it.name.equals("DaiSengokuGA.ald", ignoreCase = true) ||
            it.name.equals("DaiSengokuGM.ald", ignoreCase = true) ||
            it.name.endsWith("GM.ald", ignoreCase = true)
    }
    return hasAin && (hasRibuluo || hasBfyy || hasDaiSengoku)
}

private fun findModRootDirWithMode(
    stagingDir: File,
    targetDir: File?,
    allowTargetExistingFallback: Boolean
): File? {
    var cur = stagingDir
    while (true) {
        val children = cur.listFiles() ?: break
        if (children.any { it.isFile && isEligibleModFile(it, it.name, targetDir, allowTargetExistingFallback) }) {
            return cur
        }
        val nonHiddenDirs = children.filter { it.isDirectory && !isIgnoredModDir(it) }
        val dirsWithEligible = nonHiddenDirs.filter { d ->
            childDirContainsEligibleModFiles(d, cur, targetDir, allowTargetExistingFallback)
        }
        if (dirsWithEligible.size == 1) {
            val onlyDir = dirsWithEligible[0]
            if (!isProtectedModAssetSubdir(onlyDir, targetDir)) {
                cur = onlyDir
                continue
            }
        }
        if (dirsWithEligible.isNotEmpty() &&
            subtreeContainsEligibleModFiles(cur, cur, targetDir, allowTargetExistingFallback)
        ) {
            return cur
        }
        break
    }
    return null
}

private fun findModRootDir(
    stagingDir: File,
    targetDir: File? = null,
    isCnPatch: Boolean = false
): File {
    // Prefer recognized engine assets first so incidental existing files (e.g. top-level readme.txt
    // alongside wrapper/Game.ain) never prevent descending into the real payload wrapper directory.
    findModRootDirWithMode(stagingDir, targetDir, allowTargetExistingFallback = false)?.let { return it }
    if (targetDir != null && targetDir.isDirectory) {
        findModRootDirWithMode(stagingDir, targetDir, allowTargetExistingFallback = true)?.let { return it }
    }
    throw GameList.InstallFailureException(
        if (isCnPatch) R.string.cn_patch_invalid_package else R.string.mod_invalid_package
    )
}

private fun pruneEmptyParentDirs(startDir: File?, stopDir: File) {
    val stopCanonical = try { stopDir.canonicalFile } catch (_: Throwable) { stopDir.absoluteFile }
    var cur = startDir
    while (cur != null) {
        val curCanonical = try { cur.canonicalFile } catch (_: Throwable) { cur.absoluteFile }
        if (curCanonical == stopCanonical ||
            !curCanonical.path.startsWith("${stopCanonical.path}${File.separator}")
        ) {
            break
        }
        val children = cur.listFiles() ?: break
        if (children.size == 1 &&
            children[0].name == AppStorage.NOMEDIA &&
            java.nio.file.Files.isRegularFile(children[0].toPath(), java.nio.file.LinkOption.NOFOLLOW_LINKS)
        ) {
            if (!children[0].delete() && children[0].exists()) {
                break
            }
        } else if (children.isNotEmpty()) {
            break
        }
        if (!cur.delete()) {
            break
        }
        cur = cur.parentFile
    }
}

internal fun isEvenicle2CnPatchJunkRelPath(relPath: String): Boolean {
    val norm = relPath.replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val fileNameLower = norm.substringAfterLast('/').lowercase()
    return fileNameLower.endsWith(".exe") ||
        fileNameLower.endsWith(".dll") ||
        fileNameLower.endsWith(".torrent") ||
        fileNameLower == "staff.png" ||
        (fileNameLower.startsWith("请读我") && fileNameLower.endsWith(".png"))
}

/**
 * PC Evenicle 2 CN patch archives place `Evenicle2.ain` and `Evenicle2EX.ex` under `mai/sc/`
 * alongside `mai/word.mai` for `mai.dll` redirection. Promote `mai/sc/` script/ex files up to
 * the patch root so `xsystem4` loads the patched files directly while keeping `mai/word.mai`.
 */
internal fun normalizeEvenicle2CnPatchStaging(stagingDir: File) {
    if (!stagingDir.isDirectory) return
    val maiDirs = stagingDir.walkTopDown()
        .filter { it.isDirectory && it.name.equals("mai", ignoreCase = true) }
        .toList()
    for (maiDir in maiDirs) {
        val patchRoot = maiDir.parentFile ?: continue
        val maiChildren = maiDir.listFiles() ?: continue
        val scDir = maiChildren.firstOrNull { it.isDirectory && it.name.equals("sc", ignoreCase = true) }
            ?: continue
        val scFiles = scDir.listFiles()?.filter { it.isFile }.orEmpty()
        if (scFiles.none {
                it.name.endsWith(".ain", ignoreCase = true) ||
                    it.name.endsWith(".ex", ignoreCase = true)
            }
        ) {
            continue
        }
        for (f in scFiles) {
            val dest = File(patchRoot, f.name)
            if (dest.exists() && !dest.delete()) {
                throw IOException("Failed to replace staging file: $dest")
            }
            if (!f.renameTo(dest)) {
                f.copyTo(dest, overwrite = true)
                f.delete()
            }
        }
        for (subName in arrayOf("sc", "enc", "org", "pic")) {
            val subDir = maiChildren.firstOrNull { it.isDirectory && it.name.equals(subName, ignoreCase = true) }
            if (subDir != null && subDir.listFiles()?.isEmpty() == true) {
                subDir.delete()
            }
        }
    }
}

internal fun restoreVanillaFromModDir(targetDir: File) {
    InstalledModInfo.delete(targetDir)
    val canonicalTarget = try {
        targetDir.canonicalPath
    } catch (_: Throwable) {
        targetDir.absolutePath
    }
    targetDir.walkBottomUp()
        .filter {
            it.isFile && (it.name.endsWith(".vanilla.bak.tmp") ||
                (it.name.startsWith(".mod_apply_") && it.name.endsWith(".tmp")))
        }
        .forEach { it.delete() }

    val manifestFile = File(targetDir, ".mod_installed_files.txt")
    if (manifestFile.exists()) {
        val parentsToPrune = linkedSetOf<File>()
        for (rel in manifestFile.readLines()) {
            val trimmed = rel.trim().replace('\\', '/')
            if (trimmed.isEmpty() || trimmed.startsWith("/") || trimmed.contains("..")) continue
            val f = File(targetDir, trimmed)
            val safeInside = try {
                val cp = f.canonicalPath
                cp.startsWith("$canonicalTarget${File.separator}")
            } catch (_: Throwable) {
                false
            }
            if (safeInside && (!f.exists() || f.isFile)) {
                val hasBak = File(f.parentFile, "${f.name}.vanilla.bak").isFile
                if (!hasBak) {
                    f.delete()
                    f.parentFile?.let { parentsToPrune.add(it) }
                }
            }
        }
        // Batch sibling removals so a large asset directory is not listed for every file.
        for (parent in parentsToPrune) pruneEmptyParentDirs(parent, targetDir)
        manifestFile.delete()
    }
    val asraIni = File(targetDir, "AsraTest.ini")
    if (asraIni.isFile && !File(targetDir, "AsraTest.ini.vanilla.bak").isFile) {
        asraIni.delete()
    }
    val bakFiles = targetDir.walkBottomUp().filter { it.isFile && it.name.endsWith(".vanilla.bak") }.toList()
    for (bak in bakFiles) {
        val origName = bak.name.removeSuffix(".vanilla.bak")
        val origFile = File(bak.parentFile, origName)
        val tmpRestore = File(bak.parentFile, ".restore_${origName}.tmp")
        tmpRestore.delete()
        if (origFile.exists()) {
            origFile.delete()
        }
        if (!bak.renameTo(origFile)) {
            try {
                bak.copyTo(tmpRestore, overwrite = true)
                if (origFile.exists()) {
                    origFile.delete()
                }
                if (!tmpRestore.renameTo(origFile)) {
                    tmpRestore.copyTo(origFile, overwrite = true)
                    tmpRestore.delete()
                }
                bak.delete()
            } finally {
                tmpRestore.delete()
            }
        }
    }
}

private fun copyFileBuffered(src: File, dst: File, buf: ByteArray, checkCancelled: (() -> Unit)?) {
    var sinceCancel = 0L
    src.inputStream().use { input ->
        dst.outputStream().use { output ->
            while (true) {
                val n = input.read(buf)
                if (n < 0) break
                if (n > 0) {
                    output.write(buf, 0, n)
                    sinceCancel += n
                    if (sinceCancel >= 1024L * 1024L) {
                        sinceCancel = 0L
                        checkCancelled?.invoke()
                    }
                }
            }
            output.flush()
        }
    }
}

private fun isRibuluoUidFile(file: File, prefix: String): Boolean {
    if (!file.isFile) return false
    val len = file.length()
    if (len < prefix.length || len > 4096L) return false
    return try {
        val head = ByteArray(prefix.length)
        file.inputStream().use { input ->
            var read = 0
            while (read < head.size) {
                val n = input.read(head, read, head.size - read)
                if (n <= 0) return false
                read += n
            }
        }
        String(head, Charsets.UTF_8) == prefix
    } catch (_: Throwable) {
        false
    }
}

@JvmOverloads
internal fun applyModStagingToGameDirInternal(
    stagingDir: File,
    targetDir: File,
    cleanReplaceIfStandalone: Boolean = true,
    isCnPatch: Boolean = false,
    allowEvenicle2IncrementalDetect: Boolean = false,
    checkCancelled: (() -> Unit)? = null,
    onProgress: ((doneFiles: Int, totalFiles: Int, currentName: String) -> Unit)? = null
): Boolean {
    // Allow cancellation only before live targetDir mutation starts (restoreVanilla / file replacements).
    checkCancelled?.invoke()
    val targetGameId = GameCatalog.classifyDirectory(targetDir, targetDir.name)
    val isEvenicle2Target = isCnPatch && targetGameId == GameCatalog.ID_EVENICLE2
    val isSeriesModGame = !isCnPatch && OnlineInstaller.supportsCanonicalModSeries(targetGameId)
    if (isEvenicle2Target) {
        normalizeEvenicle2CnPatchStaging(stagingDir)
    }
    val modRoot = findModRootDir(stagingDir, targetDir = targetDir, isCnPatch = isCnPatch)
    val isFullStandalone = isStandaloneFullModDir(modRoot)
    val isDaiSengokuMod = modRoot.listFiles()?.any { child ->
        child.isFile && (
            child.name.equals("DaiSengoku.ain", ignoreCase = true) ||
                child.name.equals("DaiSengokuGA.ald", ignoreCase = true) ||
                child.name.equals("DaiSengokuGM.ald", ignoreCase = true) ||
                child.name.equals("愴崙儔儞僗GM.ald", ignoreCase = true) ||
                child.name.equals("戦国ランスGM.ald", ignoreCase = true) ||
                child.name.equals("战国兰斯GM.ald", ignoreCase = true) ||
                child.name.equals("SengokuRanceGM.ald", ignoreCase = true) ||
                child.name.equals("Rance7GM.ald", ignoreCase = true) ||
                child.name.equals("AliceCNGM.ald", ignoreCase = true)
            )
    } == true
    val modFiles = modRoot.walkTopDown().filter { it.isFile }.toList()
    val acceptedFiles = modFiles.mapNotNull { srcFile ->
        val rawRelPath = srcFile.relativeTo(modRoot).path.replace('\\', '/')
        val relPath = if (isDaiSengokuMod && rawRelPath.startsWith("NSPic/", ignoreCase = true)) {
            "NSPicDSR/" + rawRelPath.substring("NSPic/".length)
        } else {
            rawRelPath
        }
        val isEngineRcLeaf = isModEngineRcName(relPath)
        val hasIgnoredMacOsDir = relPath.split('/').any { it.equals("__MACOSX", ignoreCase = true) }
        if (relPath.isEmpty() ||
            (relPath.startsWith(".") && !isEngineRcLeaf) ||
            relPath.contains("..") ||
            hasIgnoredMacOsDir ||
            relPath.endsWith(".vanilla.bak", ignoreCase = true) ||
            relPath.endsWith(".vanilla.bak.tmp", ignoreCase = true) ||
            NativeGameImport.skip(rawRelPath) ||
            NativeGameImport.skip(relPath) ||
            (isEvenicle2Target && isEvenicle2CnPatchJunkRelPath(relPath))
        ) {
            null
        } else {
            srcFile to relPath
        }
    }
    if (acceptedFiles.isEmpty()) {
        throw GameList.InstallFailureException(
            if (isCnPatch) R.string.cn_patch_invalid_package else R.string.mod_invalid_package
        )
    }
    val effectiveCleanReplace = if (isEvenicle2Target && cleanReplaceIfStandalone && allowEvenicle2IncrementalDetect) {
        modFiles.any { it.name.equals("Evenicle2CG.afa", ignoreCase = true) }
    } else {
        cleanReplaceIfStandalone
    }
    val nonVanillaBaseline = isSeriesModGame &&
        Item.detectInstalledMod(targetDir) &&
        !Item.canRestoreVanillaDir(targetDir)
    if (nonVanillaBaseline) {
        val existingGroup = InstalledModInfo.readOrInfer(targetDir)?.group.orEmpty()
            .ifBlank { OnlineInstaller.inferModGroup("", targetDir) }
        val incomingGroup = OnlineInstaller.inferModGroup("", modRoot)
        if (OnlineInstaller.groupsConflict(incomingGroup, existingGroup)) {
            throw GameList.InstallFailureException(R.string.uninstall_mod_no_backup_msg)
        }
        val marker = File(targetDir, Item.NON_VANILLA_BASELINE_MARKER)
        if (!marker.isFile) {
            val markerTmp = File(targetDir, "${Item.NON_VANILLA_BASELINE_MARKER}.tmp")
            markerTmp.outputStream().use { out ->
                out.write("preinstalled-mod\n".toByteArray(Charsets.UTF_8))
                out.flush()
                out.fd.sync()
            }
            if (!markerTmp.renameTo(marker)) {
                markerTmp.delete()
                throw IOException("Failed to commit non-vanilla baseline marker: $marker")
            }
        }
    }
    val preservedUidFiles = LinkedHashMap<String, ByteArray>()
    if (!isCnPatch && effectiveCleanReplace) {
        for ((uidName, uidPrefix) in arrayOf("AsraTest.ini" to "DKuid:", "AsraBound.ini" to "bound:")) {
            val uidFile = File(targetDir, uidName)
            if (isRibuluoUidFile(uidFile, uidPrefix)) {
                try {
                    preservedUidFiles[uidName] = uidFile.readBytes()
                } catch (_: Throwable) {
                    // Best-effort preservation across MOD upgrades
                }
            }
        }
    }
    if (effectiveCleanReplace && (Item.detectInstalledMod(targetDir) || Item.canRestoreVanillaDir(targetDir))) {
        restoreVanillaFromModDir(targetDir)
    }

    val manifestFile = File(targetDir, ".mod_installed_files.txt")
    val addedFiles = linkedSetOf<String>()
    if (manifestFile.exists()) {
        manifestFile.readLines().map { it.trim() }
            .filter { it.isNotEmpty() && !it.contains("..") }
            .forEach { addedFiles.add(it) }
    }
    var persistedFiles: Set<String>? = null
    fun persistAddedFiles() {
        if (addedFiles == persistedFiles) return
        val manifestTmp = File(targetDir, ".mod_installed_files.txt.tmp")
        manifestTmp.outputStream().use { out ->
            out.write(addedFiles.joinToString("\n").toByteArray(Charsets.UTF_8))
            out.flush()
            out.fd.sync()
        }
        if (!manifestTmp.renameTo(manifestFile)) {
            throw IOException("Failed to commit mod file journal: $manifestFile")
        }
        persistedFiles = addedFiles.toSet()
    }
    val addedFileNames = java.util.TreeSet(String.CASE_INSENSITIVE_ORDER).apply { addAll(addedFiles) }
    val dirListingCache = HashMap<String, ModDirectoryIndex>()
    val plannedDestByKey = HashMap<String, File>()
    val resolvedDestinations = ArrayList<Triple<File, String, File>>(acceptedFiles.size)
    val copyBuf = ByteArray(256 * 1024)
    var failure: Throwable? = null
    try {
        for ((srcFile, relPath) in acceptedFiles) {
            val resolvedFile = resolveCaseInsensitiveDest(targetDir, relPath, dirListingCache)
            val destFile = if (resolvedFile.exists()) {
                resolvedFile
            } else {
                val resolvedRel = resolvedFile.relativeTo(targetDir).path.replace('\\', '/')
                val normKey = resolvedRel.lowercase(java.util.Locale.ROOT)
                val repairedKey = if (resolvedRel.any { it.code >= 0x80 }) {
                    ArchiveExtractor.repairSjisAsGbkMojibake(resolvedRel).lowercase(java.util.Locale.ROOT)
                } else null
                plannedDestByKey[normKey]
                    ?: repairedKey?.let { plannedDestByKey[it] }
                    ?: resolvedFile.also { planned ->
                        plannedDestByKey[normKey] = planned
                        if (repairedKey != null) plannedDestByKey[repairedKey] = planned
                    }
            }
            val parent = destFile.parentFile
            if (parent != null && !parent.exists()) {
                parent.mkdirs()
                var ancestor: File? = parent
                while (ancestor != null) {
                    dirListingCache.remove(ancestor.path)
                    if (ancestor == targetDir) break
                    ancestor = ancestor.parentFile
                }
            }
            val destRelPath = destFile.relativeTo(targetDir).path.replace('\\', '/')
            if (!destFile.exists() && addedFileNames.add(destRelPath)) {
                addedFiles.add(destRelPath)
            }
            resolvedDestinations.add(Triple(srcFile, destRelPath, destFile))
        }
        if (addedFiles.isNotEmpty() || manifestFile.exists()) {
            persistAddedFiles()
        }
        var lastApplyProgressMs = 0L
        val totalAccepted = resolvedDestinations.size
        for ((idx, item) in resolvedDestinations.withIndex()) {
            val (srcFile, destRelPath, destFile) = item
            if (onProgress != null) {
                val now = System.nanoTime() / 1_000_000L
                if (idx == 0 || idx == totalAccepted - 1 || now - lastApplyProgressMs >= 150L) {
                    lastApplyProgressMs = now
                    onProgress(idx + 1, totalAccepted, destRelPath)
                }
            }
            val wasAddedByMod = addedFileNames.contains(destRelPath)
            destFile.parentFile?.mkdirs()
            if (destFile.exists()) {
                if (!wasAddedByMod) {
                    val bakFile = File(destFile.parentFile, "${destFile.name}.vanilla.bak")
                    if (!bakFile.exists()) {
                        val tmpBak = File(destFile.parentFile, "${destFile.name}.vanilla.bak.tmp")
                        tmpBak.delete()
                        try {
                            copyFileBuffered(destFile, tmpBak, copyBuf, null)
                        } catch (t: Throwable) {
                            tmpBak.delete()
                            throw t
                        }
                        if (!bakFile.exists()) {
                            if (!tmpBak.renameTo(bakFile)) {
                                tmpBak.delete()
                                throw IOException("Failed to commit vanilla backup: $bakFile")
                            }
                        } else {
                            tmpBak.delete()
                        }
                    }
                }
            }

            val tmpDest = File(destFile.parentFile, ".mod_apply_${destFile.name}.tmp")
            tmpDest.delete()
            if (!srcFile.renameTo(tmpDest)) {
                try {
                    copyFileBuffered(srcFile, tmpDest, copyBuf, null)
                } catch (t: Throwable) {
                    tmpDest.delete()
                    throw t
                }
                srcFile.delete()
            }
            if (destFile.exists()) {
                destFile.delete()
            }
            if (!tmpDest.renameTo(destFile)) {
                copyFileBuffered(tmpDest, destFile, copyBuf, null)
                tmpDest.delete()
            }
        }
        for ((uidName, uidBytes) in preservedUidFiles) {
            val incomingHasFile = resolvedDestinations.any { it.second.equals(uidName, ignoreCase = true) }
            if (!incomingHasFile) {
                val dst = File(targetDir, uidName)
                if (!dst.exists()) {
                    val tmpUid = File(targetDir, ".mod_apply_${uidName}.tmp")
                    tmpUid.delete()
                    tmpUid.outputStream().use { out ->
                        out.write(uidBytes)
                        out.flush()
                        out.fd.sync()
                    }
                    if (!tmpUid.renameTo(dst)) {
                        copyFileBuffered(tmpUid, dst, copyBuf, null)
                        tmpUid.delete()
                    }
                }
            }
        }
        if (File(targetDir, "Rance10.ain").isFile &&
            !File(targetDir, "AsraTest.ini.vanilla.bak").isFile
        ) {
            addedFiles.add("AsraTest.ini")
        }
    } catch (t: Throwable) {
        failure = t
        throw t
    } finally {
        if (addedFiles.isNotEmpty() || manifestFile.exists()) {
            try {
                persistAddedFiles()
            } catch (t: Throwable) {
                if (failure != null) {
                    failure.addSuppressed(t)
                } else {
                    throw t
                }
            }
        }
    }
    return effectiveCleanReplace || isFullStandalone
}

private fun File.isModDestination(file: Boolean): Boolean =
    if (file) isFile && !name.endsWith(".vanilla.bak") && !name.endsWith(".vanilla.bak.tmp")
    else isDirectory

// Only the planning pass has a stable directory listing. Callers that write files as
// they go must see the latest directory contents on every lookup.
internal class ModDirectoryIndex(dir: File) {
    private val children = dir.listFiles().orEmpty()
    private val files by lazy(LazyThreadSafetyMode.NONE) { index(file = true) }
    private val directories by lazy(LazyThreadSafetyMode.NONE) { index(file = false) }
    private val repairedFiles by lazy(LazyThreadSafetyMode.NONE) { index(file = true, repair = true) }
    private val repairedDirectories by lazy(LazyThreadSafetyMode.NONE) { index(file = false, repair = true) }

    private fun index(file: Boolean, repair: Boolean = false): Map<String, File> {
        val names = java.util.TreeMap<String, File>(String.CASE_INSENSITIVE_ORDER)
        for (child in children) {
            val name = child.name
            if (repair && name.all { it.code < 0x80 }) continue
            if (!child.isModDestination(file)) continue
            val key = if (repair) ArchiveExtractor.repairSjisAsGbkMojibake(name) else name
            // Keep the first eligible entry from listFiles(), even if two names fold to one key.
            names.putIfAbsent(key, child)
        }
        return names
    }

    fun find(name: String, file: Boolean): File? {
        (if (file) files else directories)[name]?.let { return it }
        if (name.all { it.code < 0x80 }) return null
        return (if (file) repairedFiles else repairedDirectories)[ArchiveExtractor.repairSjisAsGbkMojibake(name)]
    }
}

private fun File.findModDestination(name: String, file: Boolean): File? {
    val children = listFiles() ?: return null
    children.firstOrNull { it.name.equals(name, ignoreCase = true) && it.isModDestination(file) }
        ?.let { return it }
    if (name.all { it.code < 0x80 }) return null
    val repaired = ArchiveExtractor.repairSjisAsGbkMojibake(name)
    return children.firstOrNull { child ->
        child.name.any { it.code >= 0x80 } && child.isModDestination(file) &&
            ArchiveExtractor.repairSjisAsGbkMojibake(child.name).equals(repaired, ignoreCase = true)
    }
}

internal fun resolveCaseInsensitiveDest(
    targetDir: File,
    relPath: String,
    listingCache: MutableMap<String, ModDirectoryIndex>? = null
): File {
    val parts = relPath.replace('\\', '/').split('/').filter { it.isNotEmpty() && it != "." }
    var cur = targetDir
    for ((idx, seg) in parts.withIndex()) {
        val isLast = idx == parts.lastIndex
        val matched = if (listingCache == null) {
            cur.findModDestination(seg, isLast)
        } else {
            listingCache.getOrPut(cur.path) { ModDirectoryIndex(cur) }.find(seg, isLast)
        }
        cur = matched ?: File(cur, seg)
    }
    return cur
}

internal fun isBaseInstallBloatRelPath(relPath: String, skipPatchSubdir: Boolean = true): Boolean {
    val norm = relPath.replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val segments = norm.split('/').filter { it.isNotEmpty() }
    val fileNameLower = segments.last().lowercase()
    if (fileNameLower.endsWith(".bak") && !fileNameLower.endsWith(".vanilla.bak")) {
        return true
    }
    if (fileNameLower.contains("翻墙软件")) {
        return true
    }
    val matchSeg = { seg: String ->
        seg == "cgpatch" || seg == "directx" || (skipPatchSubdir && seg == "补丁")
    }
    for (i in 0 until segments.size - 1) {
        if (matchSeg(segments[i].lowercase())) {
            return true
        }
    }
    return matchSeg(segments.last().lowercase())
}

@JvmOverloads
internal fun resolveLaunchIniFile(dir: File, prelistedFiles: List<File>? = null): File {
    val files = prelistedFiles ?: dir.listFiles()?.filter { it.isFile }.orEmpty()
    val hasHaruCnAin = files.any { it.name.equals("haru_c.ain", ignoreCase = true) }
    val hasChsTbl = files.any { it.name.equals("CHS.TBL", ignoreCase = true) }
    fun findIni(name: String): File? = files.firstOrNull { it.name == name }
        ?: files.firstOrNull { it.name.equals(name, ignoreCase = true) }
    if (hasHaruCnAin) {
        findIni("AliceStart2.ini")?.let { return it }
    }
    if (hasChsTbl) {
        findIni("AliceStart.CHS")?.let { return it }
    }
    return findIni("System40.ini")
        ?: findIni("AliceStart.ini")
        ?: findIni("AliceStart2.ini")
        ?: findIni("AliceStart.CHS")
        ?: findIni("System39.ini")
        ?: System4BootEntry.bootConfigurations(dir).firstOrNull()?.ini
        ?: File(dir, "System40.ini")
}

internal fun normalizeSystem35ScenarioIdentity(name: String): String {
    val lower = name.lowercase()
    return if (lower.endsWith("_chs.ald")) {
        lower.removeSuffix("_chs.ald") + ".ald"
    } else {
        lower
    }
}

internal fun mergeSiblingMultiDiscDirsInternal(
    searchRoot: File,
    primaryDir: File,
    checkCancelled: () -> Unit = {}
) {
    if (!GameCatalog.isSystem3xGameDir(primaryDir)) return
    val primaryCanonical = primaryDir.canonicalPath
    val primaryScenario = primaryDir.listFiles()?.firstOrNull {
        it.isFile && GameCatalog.isSystem35Scenario(it.name)
    }?.name?.let(::normalizeSystem35ScenarioIdentity)
    val dataExts = setOf("ald", "bgi", "wai", "alk", "s3l", "ini", "ain", "gr", "tbl")
    searchRoot.walkTopDown()
        .filter { d ->
            d.isDirectory && d.canonicalPath != primaryCanonical && run {
                val lower = d.path.replace('\\', '/').lowercase()
                lower.contains("disc") || lower.contains("disk") || lower.endsWith("/gamedata")
            }
        }
        .toList()
        .forEach { sibling ->
            checkCancelled()
            val files = sibling.listFiles()?.filter { it.isFile }.orEmpty()
            val otherScenario = files.firstOrNull {
                GameCatalog.isSystem35Scenario(it.name)
            }?.name?.let(::normalizeSystem35ScenarioIdentity)
            if (primaryScenario != null && otherScenario != null &&
                otherScenario != primaryScenario
            ) {
                return@forEach
            }
            for (f in files) {
                checkCancelled()
                if (NativeGameImport.skip(f.name)) continue
                val ext = f.extension.lowercase()
                if (ext !in dataExts && !f.name.equals("Alice.exe", true)) continue
                val target = File(primaryDir, f.name)
                if (!target.exists()) {
                    if (!f.renameTo(target)) {
                        f.copyTo(target, overwrite = false)
                        f.delete()
                    }
                }
            }
        }
}

internal fun preferCnRootOverInstallData(candidate: File?): File? {
    if (candidate != null &&
        candidate.name.equals("InstallData", ignoreCase = true) &&
        candidate.parentFile?.name.equals("InstallSet", ignoreCase = true)
    ) {
        val outerCnRoot = candidate.parentFile?.parentFile
        if (outerCnRoot != null && outerCnRoot.isDirectory &&
            outerCnRoot.listFiles()?.any {
                it.isFile && it.name.endsWith(".ain", ignoreCase = true) &&
                    !it.name.equals("System39.ain", ignoreCase = true)
            } == true
        ) {
            return outerCnRoot
        }
    }
    return candidate
}

internal fun overlayIxsealCnPatchIfPresent(
    searchRoots: List<File>,
    destGameDir: File,
    checkCancelled: () -> Unit = {}
) {
    if (GameCatalog.classifyDirectory(destGameDir, destGameDir.name) != GameCatalog.ID_IXSEAL) {
        return
    }
    val destCanonical = try {
        destGameDir.canonicalPath
    } catch (_: Throwable) {
        destGameDir.absolutePath
    }
    val patchRoots = mutableListOf<File>()
    for (root in searchRoots) {
        if (!root.exists()) continue
        root.walkTopDown()
            .filter { d ->
                d.isDirectory &&
                    d.name.equals("patchCN", ignoreCase = true) &&
                    !d.canonicalPath.startsWith(destCanonical + File.separator) &&
                    d.canonicalPath != destCanonical
            }
            .forEach { d ->
                val hasDirectFiles = d.listFiles()?.any {
                    it.isFile && (it.name.equals("Ixseal.ain", true) || it.name.equals("IxsealCG.afa", true))
                } == true
                if (hasDirectFiles) {
                    patchRoots.add(d)
                } else {
                    d.walkTopDown()
                        .filter { sub ->
                            sub.isDirectory && sub != d && sub.listFiles()?.any {
                                it.isFile && (it.name.equals("Ixseal.ain", true) || it.name.equals("IxsealCG.afa", true))
                            } == true
                        }
                        .sortedBy { it.name }
                        .forEach { patchRoots.add(it) }
                }
            }
    }
    for (pdir in patchRoots.distinctBy { try { it.canonicalPath } catch (_: Throwable) { it.absolutePath } }) {
        pdir.walkTopDown().forEach { f ->
            checkCancelled()
            val rel = f.relativeTo(pdir).path.replace('\\', '/')
            if (rel.isEmpty() || NativeGameImport.skip(rel) || isIxsealBloatRelPath(rel, skipPatchCnSubdir = false)) {
                return@forEach
            }
            val destFile = resolveCaseInsensitiveDest(destGameDir, rel)
            if (f.isDirectory) {
                destFile.mkdirs()
            } else if (f.isFile) {
                destFile.parentFile?.mkdirs()
                if (destFile.isFile) {
                    destFile.delete()
                }
                if (!OnlineInstaller.moveFileOrDir(f, destFile)) {
                    f.copyTo(destFile, overwrite = true)
                }
            }
        }
    }
}

internal fun mergeInstallSetData(
    searchRoots: List<File>,
    destGameDir: File,
    skipRance02Bloat: Boolean = false,
    checkCancelled: () -> Unit = {}
) {
    if (!skipRance02Bloat &&
        GameCatalog.classifyDirectory(destGameDir, destGameDir.name) != GameCatalog.ID_RANCE02
    ) {
        return
    }
    val destCanonical = try {
        destGameDir.canonicalPath
    } catch (_: Throwable) {
        destGameDir.absolutePath
    }
    val installDataDirs = mutableListOf<File>()
    for (root in searchRoots) {
        if (!root.exists()) continue
        root.walkTopDown()
            .filter { d ->
                d.isDirectory &&
                    d.name.equals("InstallData", ignoreCase = true) &&
                    d.parentFile?.name.equals("InstallSet", ignoreCase = true)
            }
            .forEach { d ->
                val dCanon = try { d.canonicalPath } catch (_: Throwable) { d.absolutePath }
                if (dCanon != destCanonical) {
                    installDataDirs.add(d)
                }
            }
    }
    for (dataDir in installDataDirs.distinctBy { try { it.canonicalPath } catch (_: Throwable) { it.absolutePath } }) {
        dataDir.walkTopDown().forEach { f ->
            checkCancelled()
            if (!f.isFile) return@forEach
            val rel = f.relativeTo(dataDir).path.replace('\\', '/')
            if (rel.isEmpty() || NativeGameImport.skip(rel) || (skipRance02Bloat && isBaseInstallBloatRelPath(rel))) {
                return@forEach
            }
            val destFile = resolveCaseInsensitiveDest(destGameDir, rel)
            if (!destFile.exists()) {
                destFile.parentFile?.mkdirs()
                f.copyTo(destFile, overwrite = false)
            }
        }
        val installSetDir = dataDir.parentFile
        if (installSetDir != null && installSetDir.name.equals("InstallSet", ignoreCase = true)) {
            val setCanon = try { installSetDir.canonicalPath } catch (_: Throwable) { installSetDir.absolutePath }
            if (setCanon.startsWith(destCanonical + File.separator) && setCanon != destCanonical) {
                installSetDir.deleteRecursively()
            }
        }
    }
}

@JvmOverloads
internal fun mergeGalzooCompanionData(
    searchRoots: List<File>,
    destGameDir: File,
    checkCancelled: () -> Unit = {}
) {
    if (GameCatalog.classifyGameRootDir(destGameDir) != GameCatalog.ID_GALZOO) {
        return
    }
    val destDataDir = File(destGameDir, "Data")
    val destDataCanon = try { destDataDir.canonicalPath } catch (_: Throwable) { destDataDir.absolutePath }
    val destCanon = try { destGameDir.canonicalPath } catch (_: Throwable) { destGameDir.absolutePath }
    val companionDataDirs = mutableListOf<File>()
    for (root in searchRoots) {
        if (!root.exists()) continue
        root.walkTopDown()
            .filter { d ->
                if (!d.isDirectory || !d.name.equals("Data", ignoreCase = true)) return@filter false
                val dCanon = try { d.canonicalPath } catch (_: Throwable) { d.absolutePath }
                if (dCanon == destDataCanon) return@filter false
                val relSegs = d.relativeTo(root).path.replace('\\', '/').split('/')
                if (relSegs.any {
                        it.equals("BackData", ignoreCase = true) ||
                            it == "补丁" ||
                            it == "备份" ||
                            it == "备份文件"
                    }
                ) {
                    return@filter false
                }
                d.listFiles()?.any { f ->
                    f.isFile && (
                        f.name.equals("PolyObj.lin", ignoreCase = true) ||
                            f.name.equals("Event.alk", ignoreCase = true) ||
                            f.name.endsWith(".dgn", ignoreCase = true)
                        )
                } == true
            }
            .forEach { companionDataDirs.add(it) }
    }
    for (dataDir in companionDataDirs.distinctBy { try { it.canonicalPath } catch (_: Throwable) { it.absolutePath } }) {
        dataDir.walkTopDown().forEach { f ->
            checkCancelled()
            if (!f.isFile) return@forEach
            val rel = f.relativeTo(dataDir).path.replace('\\', '/')
            if (rel.isEmpty() || NativeGameImport.skip(rel) || isGalzooBloatRelPath("Data/$rel")) {
                return@forEach
            }
            val destFile = resolveCaseInsensitiveDest(destDataDir, rel)
            if (!destFile.exists()) {
                destFile.parentFile?.mkdirs()
                f.copyTo(destFile, overwrite = false)
            }
        }
        val parent = dataDir.parentFile
        val dataCanon = try { dataDir.canonicalPath } catch (_: Throwable) { dataDir.absolutePath }
        if (dataCanon.startsWith(destCanon + File.separator)) {
            dataDir.deleteRecursively()
            if (parent != null && parent != destGameDir && parent.listFiles()?.isEmpty() == true) {
                parent.delete()
            }
        }
    }
}

@JvmOverloads
internal fun isSystem4GameRoot(dir: File, prelistedFiles: List<File>? = null): Boolean {
    val files = prelistedFiles ?: dir.listFiles()?.filter { it.isFile }.orEmpty()
    val fileNames = files.map { it.name }
    val hasIni = fileNames.any { GameCatalog.isSystem4LaunchIni(it) }
    val hasAin = fileNames.any {
        GameCatalog.isSystem4CodeFile(it, fileNames) { name ->
            GameCatalog.readSmallRootFile(dir, name)
        }
    }
    return (hasIni && hasAin) || System4BootEntry.bootConfigurations(dir).isNotEmpty()
}

internal fun isSystem3GameRoot(dir: File): Boolean {
    val files = dir.listFiles()?.filter { it.isFile }.orEmpty()
    if (isSystem4GameRoot(dir)) return false
    return files.any { GameCatalog.isSystem35Scenario(it.name) } ||
        GameCatalog.isLegacySystem3GameFiles(files.map { it.name })
}

private val OST_ARCHIVE_TOKEN_REGEX = Regex("(?<![a-z0-9])ost(?![a-z0-9])")

internal fun shouldSkipBaseInstallEntryInternal(relPath: String): Boolean {
    if (NativeGameImport.skip(relPath)) return true
    val fileName = relPath.substringAfterLast('/').lowercase(Locale.ROOT)
    val isArchive = fileName.endsWith(".rar") || fileName.endsWith(".zip") || fileName.endsWith(".7z")
    if (isArchive && (
            fileName.contains("sound album") ||
                fileName.contains("(flac)") ||
                OST_ARCHIVE_TOKEN_REGEX.containsMatchIn(fileName)
            )
    ) {
        return true
    }
    return false
}

internal fun findGameRootDirInternal(
    root: File,
    expectedAinName: String?,
    targetGameId: String? = null
): File? {
    fun isBackupOrPatchSubtree(dir: File): Boolean {
        val rel = dir.relativeTo(root).path.replace('\\', '/')
        return rel.split('/').any { seg ->
            seg.equals("backup", ignoreCase = true) ||
                seg.equals("BackData", ignoreCase = true) ||
                seg.equals("OLD", ignoreCase = true) ||
                seg == "补丁" ||
                seg == "汉化补丁" ||
                seg == "解答集" ||
                seg == "备份" ||
                seg == "备份文件" ||
                seg == "原版有码备份" ||
                seg == "无码补丁备份" ||
                seg == "汉化补丁备份" ||
                seg == "特典相关" ||
                seg == "全CG存档" ||
                seg == "広告" ||
                seg == "广告" ||
                seg.equals("patchCN", ignoreCase = true) ||
                seg.equals("patchWM", ignoreCase = true)
        }
    }
    val candidates = root.walkTopDown()
        .filter { d ->
            d.isDirectory && (isSystem4GameRoot(d) || isSystem3GameRoot(d))
        }
        .sortedWith(
            compareBy<File>(
                { if (isBackupOrPatchSubtree(it)) 1 else 0 },
                { it.relativeTo(root).path.length }
            )
        )
        .toList()
    if (!targetGameId.isNullOrBlank() && !targetGameId.startsWith(GameCatalog.PREFIX_CUSTOM)) {
        candidates.firstOrNull { d ->
            GameCatalog.classifyGameRootDir(d) == targetGameId
        }?.let { return it }
    }
    if (!expectedAinName.isNullOrBlank()) {
        candidates.firstOrNull { d ->
            d.listFiles()?.any {
                it.isFile && (
                    it.name.equals(expectedAinName, true) ||
                        ArchiveExtractor.repairSjisAsGbkMojibake(it.name).equals(expectedAinName, true)
                    )
            } == true
        }?.let { return it }
    }
    return candidates.firstOrNull()
}

internal fun isKichikuouBloatRelPath(relPath: String): Boolean {
    val fileNameLower = relPath.replace('\\', '/').trim('/').substringAfterLast('/').lowercase()
    return fileNameLower == "xsystem35.exe" || fileNameLower == "system35.exe"
}

@JvmOverloads
internal fun isDaiakujiBloatRelPath(relPath: String, skipDDemo0Backup: Boolean = false): Boolean {
    val norm = relPath.replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val segments = norm.split('/').filter { it.isNotEmpty() }
    if (segments.any {
            it.equals("dll", ignoreCase = true) ||
                it.equals("全cg存档", ignoreCase = true)
        }
    ) {
        return true
    }
    val fileNameLower = segments.last().lowercase()
    return fileNameLower.endsWith(".exe") ||
        fileNameLower.endsWith(".dll") ||
        fileNameLower.endsWith(".bat") ||
        fileNameLower == "_inmmcnf.ini" ||
        fileNameLower == "staff.jpg" ||
        fileNameLower == "请读我.jpg" ||
        fileNameLower == "运行游戏前必看进入方法.txt" ||
        fileNameLower == "@vieira.txt" ||
        (skipDDemo0Backup && fileNameLower == "ddemo0.alk")
}

internal fun isEvenicle2BloatRelPath(relPath: String): Boolean {
    val norm = relPath.replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val segments = norm.split('/').filter { it.isNotEmpty() }
    if (segments.any { it.equals("directx", ignoreCase = true) }) {
        return true
    }
    val fileNameLower = segments.last().lowercase()
    return fileNameLower == "evenicle2.exe" ||
        fileNameLower == "opensavefolder.exe" ||
        fileNameLower == "resetconfig.exe" ||
        fileNameLower == "uninstaller.exe" ||
        fileNameLower == "installer.exe" ||
        fileNameLower == "regclean.exe" ||
        fileNameLower == "startmenu.exe" ||
        fileNameLower == "autorun.inf" ||
        fileNameLower == "startmenu.bmp" ||
        fileNameLower == "installer.ini" ||
        fileNameLower == "installfiles.ini"
}

@JvmOverloads
internal fun isEscalayerRebootBloatRelPath(relPath: String, skipArchives: Boolean = true): Boolean {
    val norm = relPath.replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val segments = norm.split('/').filter { it.isNotEmpty() }
    if (segments.any {
            it.equals("directx", ignoreCase = true) ||
                it.equals("dll", ignoreCase = true) ||
                it.equals("备份文件", ignoreCase = true) ||
                it.equals("savedata", ignoreCase = true)
        }
    ) {
        return true
    }
    val fileNameLower = segments.last().lowercase()
    if (fileNameLower.endsWith(".exe") ||
        fileNameLower.endsWith(".dll") ||
        fileNameLower == "autorun.inf" ||
        fileNameLower == "startmenu.bmp" ||
        fileNameLower.endsWith(".docx") ||
        fileNameLower == "战力对比数字对照表.txt" ||
        fileNameLower == "战斗技能表.txt"
    ) {
        return true
    }
    if (fileNameLower.endsWith(".rar")) {
        return skipArchives ||
            fileNameLower.contains("存档") ||
            fileNameLower.contains("补丁")
    }
    return false
}

internal fun isRance04BloatRelPath(relPath: String): Boolean =
    relPath.replace('\\', '/').substringAfterLast('/').equals("RANCE4CN.EXE", true)

@JvmOverloads
internal fun isRance06BloatRelPath(relPath: String, skipPatchSubdir: Boolean = true): Boolean {
    val norm = relPath.replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val segments = norm.split('/').filter { it.isNotEmpty() }
    val fileNameLower = segments.last().lowercase()
    if (fileNameLower.endsWith(".exe") ||
        fileNameLower.endsWith(".dll") ||
        fileNameLower.endsWith(".bat") ||
        fileNameLower.endsWith(".cmd") ||
        fileNameLower.endsWith(".lnk") ||
        fileNameLower == "desktop.ini" ||
        fileNameLower == "autorun.inf" ||
        fileNameLower == "system40tcn.ini"
    ) {
        return true
    }
    if (fileNameLower.endsWith(".bak") && !fileNameLower.endsWith(".vanilla.bak")) {
        return true
    }
    val isNestedArchive = ArchiveExtractor.isSupportedArchiveName(fileNameLower)
    val matchDirSeg = { seg: String ->
        seg == "backdata" ||
            seg == "dll" ||
            seg == "cgpatch" ||
            seg == "directx" ||
            seg == "备份" ||
            seg == "备份文件" ||
            ((skipPatchSubdir || !isNestedArchive) && seg == "补丁")
    }
    for (i in 0 until segments.size - 1) {
        if (matchDirSeg(segments[i].lowercase())) {
            return true
        }
    }
    return matchDirSeg(fileNameLower)
}

internal fun isGalzooBloatRelPath(relPath: String): Boolean {
    val norm = relPath.replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val segments = norm.split('/').filter { it.isNotEmpty() }
    val fileNameLower = segments.last().lowercase()
    if (fileNameLower.endsWith(".exe") ||
        fileNameLower.endsWith(".dll") ||
        fileNameLower.endsWith(".bat") ||
        fileNameLower.endsWith(".cmd") ||
        fileNameLower.endsWith(".lnk") ||
        fileNameLower.endsWith(".mrk") ||
        fileNameLower == "galzoo.ico" ||
        fileNameLower == "desktop.ini" ||
        fileNameLower == "autorun.inf"
    ) {
        return true
    }
    if (fileNameLower.endsWith(".bak") && !fileNameLower.endsWith(".vanilla.bak")) {
        return true
    }
    val matchDirSeg = { seg: String ->
        seg == "backdata" ||
            seg == "dll" ||
            seg == "savedata" ||
            seg == "cgpatch" ||
            seg == "directx" ||
            seg == "备份" ||
            seg == "备份文件" ||
            seg == "补丁"
    }
    for (i in 0 until segments.size - 1) {
        if (matchDirSeg(segments[i].lowercase())) {
            return true
        }
    }
    return matchDirSeg(fileNameLower)
}

@JvmOverloads
internal fun isIxsealBloatRelPath(relPath: String, skipPatchCnSubdir: Boolean = true): Boolean {
    val norm = relPath.replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val segments = norm.split('/').filter { it.isNotEmpty() }
    val dirMatch: (String) -> Boolean = { seg ->
        seg == "directx" ||
            seg == "dll" ||
            seg == "backdata" ||
            seg == "savedata" ||
            seg == "备份" ||
            seg == "备份文件" ||
            seg == "原版有码备份" ||
            seg == "无码补丁备份" ||
            seg == "汉化补丁备份" ||
            seg == "特典相关" ||
            seg == "全cg存档" ||
            seg == "patchwm" ||
            (skipPatchCnSubdir && seg == "patchcn")
    }
    for (i in 0 until segments.size - 1) {
        if (dirMatch(segments[i].lowercase())) {
            return true
        }
    }
    val fileNameLower = segments.last().lowercase()
    return fileNameLower.endsWith(".exe") ||
        fileNameLower.endsWith(".dll") ||
        fileNameLower.endsWith(".bat") ||
        fileNameLower.endsWith(".cmd") ||
        fileNameLower.endsWith(".lnk") ||
        fileNameLower == "autorun.inf" ||
        fileNameLower == "desktop.ini" ||
        fileNameLower == "@vieira.txt" ||
        fileNameLower == "game uploaded by the user vieira" ||
        dirMatch(fileNameLower)
}

internal fun isHarukaBloatRelPath(relPath: String): Boolean {
    val norm = ArchiveExtractor.repairSjisAsGbkMojibake(relPath).replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val segments = norm.split('/').filter { it.isNotEmpty() }
    val dirMatch: (String) -> Boolean = { seg ->
        seg == "directx" ||
            seg == "dll" ||
            seg == "backdata" ||
            seg == "savedata" ||
            seg == "広告" ||
            seg == "广告" ||
            seg == "备份" ||
            seg == "备份文件" ||
            seg == "特典相关" ||
            seg == "全cg存档"
    }
    for (i in 0 until segments.size - 1) {
        if (dirMatch(segments[i].lowercase())) {
            return true
        }
    }
    val fileNameLower = segments.last().lowercase()
    if (fileNameLower.endsWith(".bak") && !fileNameLower.endsWith(".vanilla.bak")) {
        return true
    }
    return fileNameLower.endsWith(".exe") ||
        fileNameLower.endsWith(".dll") ||
        fileNameLower.endsWith(".bat") ||
        fileNameLower.endsWith(".cmd") ||
        fileNameLower.endsWith(".lnk") ||
        fileNameLower == "setup.bmp" ||
        fileNameLower == "autorun.inf" ||
        fileNameLower == "desktop.ini" ||
        fileNameLower == "超昂閃忍ハルカ.ico" ||
        fileNameLower == "超昂闪忍遥.ico" ||
        fileNameLower == "haruka.ico" ||
        fileNameLower == "超昂閃忍ハルカdm.dat" ||
        fileNameLower == "超昂闪忍遥dm.dat" ||
        fileNameLower == "harukadm.dat" ||
        dirMatch(fileNameLower)
}

internal fun isTsumashiboriBloatRelPath(relPath: String): Boolean {
    val norm = relPath.replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val segments = norm.split('/').filter { it.isNotEmpty() }
    val dirMatch: (String) -> Boolean = { seg ->
        seg == "backup" ||
            seg == "backdata" ||
            seg == "dll" ||
            seg == "directx" ||
            seg == "savedata" ||
            seg == "汉化补丁" ||
            seg == "解答集" ||
            seg == "补丁" ||
            seg == "备份" ||
            seg == "备份文件" ||
            seg == "全cg存档"
    }
    for (i in 0 until segments.size - 1) {
        val segLower = ArchiveExtractor.repairSjisAsGbkMojibake(segments[i]).lowercase()
        if (dirMatch(segLower) || dirMatch(segments[i].lowercase())) {
            return true
        }
    }
    val rawLeafLower = segments.last().lowercase()
    val leafLower = ArchiveExtractor.repairSjisAsGbkMojibake(segments.last()).lowercase()
    if (leafLower.endsWith(".bak") && !leafLower.endsWith(".vanilla.bak")) {
        return true
    }
    return leafLower.endsWith(".exe") ||
        leafLower.endsWith(".dll") ||
        leafLower.endsWith(".bat") ||
        leafLower.endsWith(".cmd") ||
        leafLower.endsWith(".lnk") ||
        leafLower == "请读我.txt" ||
        leafLower == "妻しぼり.ico" ||
        rawLeafLower == "嵢偟傏傝.ico" ||
        leafLower == "tsumashibori.ico" ||
        leafLower == "autorun.inf" ||
        leafLower == "desktop.ini" ||
        dirMatch(leafLower) ||
        dirMatch(rawLeafLower)
}

internal fun isTsumamigui3BloatRelPath(relPath: String): Boolean {
    val norm = relPath.replace('\\', '/').trim('/')
    if (norm.isEmpty()) return false
    val segments = norm.split('/').filter { it.isNotEmpty() }
    val dirMatch: (String) -> Boolean = { seg ->
        seg == "backup" ||
            seg == "backdata" ||
            seg == "dll" ||
            seg == "directx" ||
            seg == "savedata" ||
            seg == "manual" ||
            seg == "installinfo" ||
            seg == "license" ||
            seg == "补丁" ||
            seg == "汉化补丁" ||
            seg == "攻略" ||
            seg == "备份" ||
            seg == "备份文件" ||
            seg == "全cg存档" ||
            seg.endsWith("汉化原版")
    }
    for (i in 0 until segments.size - 1) {
        if (dirMatch(segments[i].lowercase())) return true
    }
    val leafLower = segments.last().lowercase()
    if (leafLower.endsWith(".bak") && !leafLower.endsWith(".vanilla.bak")) {
        return true
    }
    return leafLower.endsWith(".exe") ||
        leafLower.endsWith(".dll") ||
        leafLower.endsWith(".bat") ||
        leafLower.endsWith(".cmd") ||
        leafLower.endsWith(".lnk") ||
        leafLower.endsWith(".rar去掉") ||
        (leafLower.startsWith("读我") && leafLower.endsWith(".txt")) ||
        leafLower == "tsumamigui3.ico" ||
        leafLower == "autorun.inf" ||
        leafLower == "desktop.ini" ||
        dirMatch(leafLower)
}

internal fun normalizeRance06DungeonData(gameDir: File) {
    val data = gameDir.listFiles()?.firstOrNull { it.isDirectory && it.name.equals("Data", ignoreCase = true) } ?: return
    val entries = data.listFiles().orEmpty()
    if (entries.any { it.name.equals("DungeonData.dlf", ignoreCase = true) }) return
    val copyName = Regex("DungeonData\\([0-9]+\\)\\.dlf", RegexOption.IGNORE_CASE)
    val source = entries.filter { it.isFile && copyName.matches(it.name) }.minByOrNull { it.name } ?: return
    if (!source.renameTo(File(data, "DungeonData.dlf"))) {
        throw IOException("Cannot normalize dungeon data: ${source.name}")
    }
}

internal fun pruneRedundantBaseBloat(destGameDir: File) {
    val gameId = GameCatalog.classifyDirectory(destGameDir, destGameDir.name)
    if (gameId == GameCatalog.ID_RANCE06) normalizeRance06DungeonData(destGameDir)
    if (gameId != GameCatalog.ID_RANCE02 &&
        gameId != GameCatalog.ID_RANCE04 &&
        gameId != GameCatalog.ID_KICHIKUOU &&
        gameId != GameCatalog.ID_DAIAKUJI &&
        gameId != GameCatalog.ID_EVENICLE2 &&
        gameId != GameCatalog.ID_ESCALAYER_REBOOT &&
        gameId != GameCatalog.ID_RANCE06 &&
        gameId != GameCatalog.ID_GALZOO &&
        gameId != GameCatalog.ID_IXSEAL &&
        gameId != GameCatalog.ID_HARUKA &&
        gameId != GameCatalog.ID_TSUMASHIBORI &&
        gameId != GameCatalog.ID_TSUMAMIGUI3
    ) {
        return
    }
    val topFiles = destGameDir.listFiles()?.filter { it.isFile }.orEmpty()
    val hasGameData = topFiles.any {
        it.name.endsWith(".ain", ignoreCase = true) ||
            it.name.endsWith(".ald", ignoreCase = true) ||
            it.name.endsWith(".afa", ignoreCase = true)
    }
    if (!hasGameData) return
    val hasDDemoAlk = topFiles.any { it.name.equals("dDemo.alk", ignoreCase = true) }
    val dirsToDelete = mutableListOf<File>()
    val filesToDelete = mutableListOf<File>()
    destGameDir.walkTopDown().forEach { f ->
        if (f == destGameDir) return@forEach
        val rel = f.relativeTo(destGameDir).path.replace('\\', '/')
        if (f.isDirectory) {
            if ((gameId == GameCatalog.ID_RANCE02 && (
                    f.name.equals("CGpatch", ignoreCase = true) ||
                        f.name.equals("补丁", ignoreCase = true) ||
                        f.name.equals("DirectX", ignoreCase = true)
                    )) ||
                (gameId == GameCatalog.ID_EVENICLE2 && f.name.equals("DirectX", ignoreCase = true)) ||
                (gameId == GameCatalog.ID_DAIAKUJI && (
                    f.name.equals("DLL", ignoreCase = true) ||
                        f.name.equals("全CG存档", ignoreCase = true) ||
                        f.name.equals("OLD", ignoreCase = true)
                    )) ||
                (gameId == GameCatalog.ID_ESCALAYER_REBOOT && (
                    f.name.equals("备份文件", ignoreCase = true) ||
                        f.name.equals("DLL", ignoreCase = true) ||
                        f.name.equals("DirectX", ignoreCase = true) ||
                        f.name.equals("SaveData", ignoreCase = true)
                    )) ||
                (gameId == GameCatalog.ID_IXSEAL && isIxsealBloatRelPath(rel)) ||
                (gameId == GameCatalog.ID_HARUKA && isHarukaBloatRelPath(rel)) ||
                (gameId == GameCatalog.ID_TSUMASHIBORI && isTsumashiboriBloatRelPath(rel)) ||
                    (gameId == GameCatalog.ID_TSUMAMIGUI3 && isTsumamigui3BloatRelPath(rel))
            ) {
                dirsToDelete.add(f)
            } else if ((gameId == GameCatalog.ID_RANCE06 || gameId == GameCatalog.ID_GALZOO) && (
                    f.name.equals("BackData", ignoreCase = true) ||
                        f.name.equals("DLL", ignoreCase = true) ||
                        f.name.equals("CGpatch", ignoreCase = true) ||
                        f.name.equals("DirectX", ignoreCase = true) ||
                        (gameId == GameCatalog.ID_GALZOO && f.name.equals("SaveData", ignoreCase = true)) ||
                        f.name == "补丁" ||
                        f.name == "备份" ||
                        f.name == "备份文件"
                    )
            ) {
                dirsToDelete.add(f)
            }
        } else if (f.isFile && (
                (gameId == GameCatalog.ID_RANCE02 && isBaseInstallBloatRelPath(rel)) ||
                    (gameId == GameCatalog.ID_RANCE04 && isRance04BloatRelPath(rel)) ||
                    (gameId == GameCatalog.ID_KICHIKUOU && isKichikuouBloatRelPath(rel)) ||
                    (gameId == GameCatalog.ID_DAIAKUJI && isDaiakujiBloatRelPath(rel, skipDDemo0Backup = hasDDemoAlk)) ||
                    (gameId == GameCatalog.ID_EVENICLE2 && isEvenicle2BloatRelPath(rel)) ||
                    (gameId == GameCatalog.ID_ESCALAYER_REBOOT && isEscalayerRebootBloatRelPath(rel)) ||
                    (gameId == GameCatalog.ID_RANCE06 && isRance06BloatRelPath(rel, skipPatchSubdir = true)) ||
                    (gameId == GameCatalog.ID_GALZOO && isGalzooBloatRelPath(rel)) ||
                    (gameId == GameCatalog.ID_IXSEAL && isIxsealBloatRelPath(rel)) ||
                    (gameId == GameCatalog.ID_HARUKA && isHarukaBloatRelPath(rel)) ||
                    (gameId == GameCatalog.ID_TSUMASHIBORI && isTsumashiboriBloatRelPath(rel)) ||
                    (gameId == GameCatalog.ID_TSUMAMIGUI3 && isTsumamigui3BloatRelPath(rel))
                )
        ) {
            filesToDelete.add(f)
        }
    }
    for (f in filesToDelete) {
        try { f.delete() } catch (_: Throwable) {}
    }
    for (d in dirsToDelete) {
        try { d.deleteRecursively() } catch (_: Throwable) {}
    }
}
