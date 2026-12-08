package io.github.kichikuou.xsystem4

import android.content.Context
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.charset.Charset
import java.nio.file.Files
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap

object System4BootEntry {
    private const val PREFS_NAME = "alicehub_settings"
    private const val KEY_BOOT_ENTRY_PREFIX = "hub_system4_boot_entry_"
    private const val MAX_INI_BYTES = 256 * 1024

    private data class CachedBootEntries(
        val dirSignature: Long,
        val entries: List<String>
    )

    private val entriesCache = ConcurrentHashMap<String, CachedBootEntries>()

    private fun dirCacheKey(gameDir: File): String = gameDir.absolutePath

    @JvmStatic
    fun getCachedEntries(gameDir: File): List<String>? =
        entriesCache[dirCacheKey(gameDir)]?.entries

    @JvmStatic
    @JvmOverloads
    fun invalidateCache(gameDir: File? = null) {
        if (gameDir == null) {
            entriesCache.clear()
        } else {
            entriesCache.remove(dirCacheKey(gameDir))
        }
    }

    private val STANDARD_BOOT_INI_NAMES = setOf(
        "alicestart.chs",
        "alicestart.ini",
        "alicestart2.ini",
        "system40.ini"
    )

    private val CODE_NAME_REGEX = Regex("""(?im)^[\t ]*CodeName[\t ]*=[\t ]*(?:"([^"\r\n]+)"|([^\s;#\r\n]+))""")

    data class BootConfiguration(val ini: File, val script: File)

    @JvmStatic
    fun isStandardBootIni(name: String): Boolean =
        name.lowercase(Locale.ROOT) in STANDARD_BOOT_INI_NAMES

    @JvmStatic
    fun isCandidateIniFile(name: String): Boolean {
        val lower = name.lowercase(Locale.ROOT)
        return !lower.startsWith(".") &&
            lower != "system39.ini" &&
            lower != "system3.ini" &&
            (lower.endsWith(".ini") || lower == "alicestart.chs")
    }

    private fun isRegularNonSymlink(file: File): Boolean {
        return try {
            !Files.isSymbolicLink(file.toPath()) && file.isFile
        } catch (_: Throwable) {
            file.isFile
        }
    }

    private fun isDirectoryNonSymlink(file: File): Boolean {
        return try {
            !Files.isSymbolicLink(file.toPath()) && file.isDirectory
        } catch (_: Throwable) {
            file.isDirectory
        }
    }

    private fun canonicalOrAbsolute(file: File): String {
        return try {
            file.canonicalPath
        } catch (_: Throwable) {
            file.absolutePath
        }
    }

    private fun regularTopLevelFiles(dir: File): List<File> {
        if (!dir.isDirectory) return emptyList()
        return dir.listFiles()
            ?.filter { !it.name.startsWith(".") && isRegularNonSymlink(it) }
            .orEmpty()
    }

    private fun system4ScriptFiles(regularFiles: List<File>): List<File> {
        val hasChsTable = regularFiles.any { it.name.equals("chs.tbl", ignoreCase = true) }
        return regularFiles.filter { file ->
            val lower = file.name.lowercase(Locale.ROOT)
            (lower.endsWith(".ain") && lower != "system39.ain") ||
                (hasChsTable && lower.endsWith(".chs") && lower != "alicestart.chs")
        }.sortedBy { it.name }
    }

    private fun readBoundedFile(file: File): ByteArray? {
        if (!isRegularNonSymlink(file)) return null
        return try {
            val knownLen = file.length()
            if (knownLen > MAX_INI_BYTES.toLong()) return null
            file.inputStream().use { input ->
                val initCap = if (knownLen > 0L) knownLen.toInt() else 1024
                val out = ByteArrayOutputStream(initCap)
                val chunk = ByteArray(minOf(initCap.coerceAtLeast(512), 8192))
                var total = 0
                while (true) {
                    val remaining = (MAX_INI_BYTES + 1) - total
                    if (remaining <= 0) break
                    val read = input.read(chunk, 0, minOf(chunk.size, remaining))
                    if (read <= 0) break
                    total += read
                    if (total > MAX_INI_BYTES) return null
                    out.write(chunk, 0, read)
                }
                out.toByteArray()
            }
        } catch (_: Throwable) {
            null
        }
    }

    @JvmStatic
    fun extractCodeNames(raw: ByteArray): List<String> {
        if (raw.size > MAX_INI_BYTES) return emptyList()
        val result = LinkedHashSet<String>()
        runCatching { System40Ini.parse(raw).codeName }
            .getOrNull()
            ?.takeIf { it.isNotBlank() }
            ?.let { result.add(it) }

        val candidates = listOfNotNull(
            runCatching { String(raw, Charsets.UTF_8) }.getOrNull(),
            runCatching { ArchiveExtractor.decodeBestCjkText(raw, preferGbkOnTie = true) }.getOrNull(),
            runCatching { String(raw, Charset.forName("Shift_JIS")) }.getOrNull(),
            runCatching { String(raw, Charset.forName("GBK")) }.getOrNull()
        )
        for (decoded in candidates) {
            val text = decoded.removePrefix("\uFEFF")
            val match = CODE_NAME_REGEX.find(text) ?: continue
            val code = match.groupValues[1].ifEmpty { match.groupValues[2] }
            if (code.isNotBlank()) {
                result.add(code)
            }
        }
        return result.toList()
    }

    @JvmStatic
    fun resolveConfiguredScript(codeName: String, root: File): File? =
        resolveConfiguredScript(codeName, root, topLevelChildren = null)

    private fun resolveConfiguredScript(
        codeName: String,
        root: File,
        topLevelChildren: Array<out File>?
    ): File? {
        val path = codeName.replace('\\', '/')
        if (path.startsWith("/") || path.contains('\u0000')) return null
        val components = path.split('/').filter { it.isNotEmpty() && it != "." }
        if (components.isEmpty()) return null
        if (components.first().contains(':')) return null
        if (components.any { it == ".." }) return null

        val leafLower = components.last().lowercase(Locale.ROOT)
        val validLeaf = (leafLower.endsWith(".ain") && leafLower != "system39.ain") ||
            (leafLower.endsWith(".chs") && leafLower != "alicestart.chs")
        if (!validLeaf) return null

        var directory = root
        for (i in components.indices) {
            val leaf = components[i]
            val children = if (i == 0 && topLevelChildren != null) {
                topLevelChildren
            } else {
                directory.listFiles() ?: return null
            }
            val match = children.firstOrNull { it.name == leaf }
                ?: children.firstOrNull { it.name.equals(leaf, ignoreCase = true) }
                ?: children.firstOrNull {
                    ArchiveExtractor.repairSjisAsGbkMojibake(it.name).equals(leaf, ignoreCase = true)
                }
                ?: return null
            if (i == components.lastIndex) {
                return if (isRegularNonSymlink(match)) match else null
            }
            if (!isDirectoryNonSymlink(match)) return null
            directory = match
        }
        return null
    }

    private data class BootScanResult(
        val configurations: List<BootConfiguration>,
        val rawByName: Map<String, ByteArray>,
        val hasNestedCodeName: Boolean
    )

    private fun isNestedCodeNamePath(codeName: String): Boolean {
        val path = codeName.replace('\\', '/')
        if (path.startsWith("/") || path.contains('\u0000')) return false
        val components = path.split('/').filter { it.isNotEmpty() && it != "." }
        return components.size > 1 && !components.first().contains(':') && components.none { it == ".." }
    }

    @JvmStatic
    fun bootConfigurations(dir: File): List<BootConfiguration> {
        if (!dir.isDirectory) return emptyList()
        val rawChildren = dir.listFiles() ?: return emptyList()
        val regularFiles = rawChildren.filter { !it.name.startsWith(".") && isRegularNonSymlink(it) }
        return bootConfigurationsWithRaw(regularFiles, dir, rawChildren).configurations
    }

    private fun bootConfigurations(
        regularFiles: List<File>,
        root: File,
        topLevelChildren: Array<out File>? = null
    ): List<BootConfiguration> =
        bootConfigurationsWithRaw(regularFiles, root, topLevelChildren).configurations

    private fun bootConfigurationsWithRaw(
        regularFiles: List<File>,
        root: File,
        topLevelChildren: Array<out File>? = null
    ): BootScanResult {
        val rawByName = HashMap<String, ByteArray>()
        var hasNestedCodeName = false
        val configs = regularFiles
            .filter { isCandidateIniFile(it.name) }
            .sortedBy { it.name }
            .mapNotNull { file ->
                val raw = readBoundedFile(file) ?: return@mapNotNull null
                rawByName[file.name] = raw
                val codes = extractCodeNames(raw)
                var matchedScript: File? = null
                for (code in codes) {
                    if (isNestedCodeNamePath(code)) {
                        hasNestedCodeName = true
                    }
                    if (matchedScript == null) {
                        matchedScript = resolveConfiguredScript(code, root, topLevelChildren)
                    }
                }
                matchedScript?.let { BootConfiguration(file, it) }
            }
        return BootScanResult(configs, rawByName, hasNestedCodeName)
    }

    @JvmStatic
    fun iniUsesDaiSengokuSaveFolder(iniFile: File): Boolean? {
        val raw = readBoundedFile(iniFile) ?: return null
        return iniUsesDaiSengokuSaveFolder(raw)
    }

    internal fun iniUsesDaiSengokuSaveFolder(raw: ByteArray): Boolean {
        val text = (runCatching { String(raw, Charsets.UTF_8) }.getOrNull()
            ?: String(raw, Charsets.ISO_8859_1)).removePrefix("\uFEFF")
        for (rawLine in text.lineSequence()) {
            val line = rawLine.trim()
            if (line.isEmpty() || line.startsWith(";") || line.startsWith("#") || line.startsWith("//")) {
                continue
            }
            val eq = line.indexOf('=')
            if (eq < 0) continue
            val key = line.substring(0, eq).trim()
            if (!key.equals("SaveFolder", ignoreCase = true)) continue
            var value = line.substring(eq + 1).trim()
            if (value.startsWith("\"")) {
                val rest = value.substring(1)
                val close = rest.indexOf('"')
                value = if (close >= 0) rest.substring(0, close) else rest
            } else {
                for (marker in listOf(";", "#", "//")) {
                    val idx = value.indexOf(marker)
                    if (idx >= 0) {
                        value = value.substring(0, idx)
                    }
                }
                value = value.trim()
            }
            return value.equals("SaveDataDSR", ignoreCase = true)
        }
        return false
    }

    @JvmStatic
    fun usesDaiSengokuSaveFolder(gameDir: File): Boolean =
        usesDaiSengokuSaveFolder(gameDir, prelistedFiles = null, preReadIniFile = null, preReadIniBytes = null)

    internal fun usesDaiSengokuSaveFolder(
        gameDir: File,
        prelistedFiles: List<File>?,
        preReadIniFile: File? = null,
        preReadIniBytes: ByteArray? = null
    ): Boolean {
        val candidates = prelistedFiles ?: gameDir.listFiles()?.filter { it.isFile }.orEmpty()
        for (fileName in listOf("System40.ini", "AliceStart.ini")) {
            val iniFile = candidates.firstOrNull { it.name == fileName && !it.name.startsWith(".") }
                ?: candidates.firstOrNull { it.name.equals(fileName, ignoreCase = true) && !it.name.startsWith(".") }
                ?: continue
            if (!isRegularNonSymlink(iniFile)) continue
            if (preReadIniFile != null && preReadIniBytes != null &&
                preReadIniBytes.size <= MAX_INI_BYTES &&
                iniFile.name == preReadIniFile.name
            ) {
                return iniUsesDaiSengokuSaveFolder(preReadIniBytes)
            }
            val usesDsr = iniUsesDaiSengokuSaveFolder(iniFile)
            if (usesDsr != null) return usesDsr
        }
        return false
    }

    @JvmStatic
    fun usesDaiSengokuSaveFolder(gameDir: File, target: File): Boolean =
        usesDaiSengokuSaveFolder(gameDir, target, prelistedFiles = null, preReadIniFile = null, preReadIniBytes = null)

    internal fun usesDaiSengokuSaveFolder(
        gameDir: File,
        target: File,
        prelistedFiles: List<File>?,
        preReadIniFile: File? = null,
        preReadIniBytes: ByteArray? = null
    ): Boolean {
        if (target.path == gameDir.path || canonicalOrAbsolute(target) == canonicalOrAbsolute(gameDir)) {
            return usesDaiSengokuSaveFolder(gameDir, prelistedFiles, preReadIniFile, preReadIniBytes)
        }
        val lower = target.name.lowercase(Locale.ROOT)
        return if (lower.endsWith(".ini") || lower == "alicestart.chs") {
            if (preReadIniFile != null && preReadIniBytes != null &&
                preReadIniBytes.size <= MAX_INI_BYTES &&
                target.name == preReadIniFile.name &&
                isRegularNonSymlink(target)
            ) {
                iniUsesDaiSengokuSaveFolder(preReadIniBytes)
            } else {
                iniUsesDaiSengokuSaveFolder(target) == true
            }
        } else {
            false
        }
    }

    private fun isBootSignatureRelevant(file: File): Boolean {
        if (file.isDirectory) return !file.name.startsWith(".")
        val lower = file.name.lowercase(Locale.ROOT)
        return isCandidateIniFile(file.name) ||
            lower.endsWith(".ain") ||
            lower.endsWith(".chs") ||
            lower == "chs.tbl" ||
            lower == "system39.ini" ||
            lower == "system39.ain" ||
            lower == "system3.ini" ||
            lower.endsWith("sa.ald") ||
            lower.endsWith("sa_chs.ald") ||
            lower == "adisk.ald" ||
            lower.endsWith(".dat")
    }

    private fun computeBootDirSignature(children: Array<out File>): Long {
        // Order-independent hash over boot-relevant entries (name, type, size, mtime)
        // so adding/deleting/editing any INI/script/subdir invalidates immediately.
        var sum = 0L
        var xor = 0L
        var count = 0
        for (child in children) {
            if (!isBootSignatureRelevant(child)) continue
            count++
            val isDir = child.isDirectory
            var h = child.name.hashCode().toLong() * 0x9E3779B97F4A7C15UL.toLong()
            h = h xor (if (isDir) 0x517CC1B727220A95L else child.length() * 31L)
            h = h xor (child.lastModified() * 0x2545F4914F6CDD1DL)
            sum += h
            xor = xor xor java.lang.Long.rotateLeft(h, 17)
        }
        return (count.toLong() shl 48) xor sum xor xor
    }

    @JvmStatic
    fun listEntries(gameDir: File): List<String> =
        listEntries(gameDir, prelistedChildren = null)

    internal fun listEntries(gameDir: File, prelistedChildren: Array<out File>?): List<String> {
        if (prelistedChildren == null && !gameDir.isDirectory) {
            entriesCache.remove(dirCacheKey(gameDir))
            return emptyList()
        }
        val rawChildren = prelistedChildren ?: gameDir.listFiles() ?: return emptyList()
        val cacheKey = dirCacheKey(gameDir)
        val sig = computeBootDirSignature(rawChildren)
        entriesCache[cacheKey]?.let { cached ->
            if (cached.dirSignature == sig) {
                return cached.entries
            }
        }

        val allFiles = rawChildren.filter { it.isFile }
        if (GameCatalog.isSystem3xGameFiles(allFiles.map { it.name })) {
            entriesCache[cacheKey] = CachedBootEntries(sig, emptyList())
            return emptyList()
        }
        val regularFiles = allFiles.filter { !it.name.startsWith(".") && isRegularNonSymlink(it) }
        val scripts = system4ScriptFiles(regularFiles)
        val bootScan = bootConfigurationsWithRaw(regularFiles, gameDir, rawChildren)
        val configurations = bootScan.configurations
        val rawIniByName = bootScan.rawByName
        val configuredScripts = configurations.map { canonicalOrAbsolute(it.script) }.toSet()

        var hasIsolatedSaves = false
        for (fileName in listOf("System40.ini", "AliceStart.ini")) {
            val iniFile = regularFiles.firstOrNull { it.name == fileName }
                ?: regularFiles.firstOrNull { it.name.equals(fileName, ignoreCase = true) }
                ?: continue
            val raw = rawIniByName[iniFile.name] ?: readBoundedFile(iniFile)
            if (raw != null) {
                hasIsolatedSaves = iniUsesDaiSengokuSaveFolder(raw)
                break
            }
        }
        if (!hasIsolatedSaves) {
            hasIsolatedSaves = configurations.any { cfg ->
                val raw = rawIniByName[cfg.ini.name]
                if (raw != null) iniUsesDaiSengokuSaveFolder(raw) else iniUsesDaiSengokuSaveFolder(cfg.ini) == true
            }
        }

        val entries = configurations.map { it.ini } + scripts.filter { script ->
            !configuredScripts.contains(canonicalOrAbsolute(script)) &&
                (!hasIsolatedSaves || script.name.equals("alicecn.ain", ignoreCase = true))
        }
        val hasStandardIni = regularFiles.any { isStandardBootIni(it.name) }
        val result = if (entries.size > 1 || (hasStandardIni && entries.any { !isStandardBootIni(it.name) })) {
            entries.map { it.name }
        } else {
            emptyList()
        }
        if (bootScan.hasNestedCodeName) {
            // Nested CodeName targets live below top-level subdirectories whose additions/removals
            // don't update top-level directory mtimes, so bypass caching for those directories.
            entriesCache.remove(cacheKey)
        } else {
            entriesCache[cacheKey] = CachedBootEntries(sig, result)
        }
        return result
    }

    @JvmStatic
    fun resolveDefaultLaunchTarget(gameDir: File): File =
        resolveDefaultLaunchTarget(gameDir, prelistedFiles = null)

    internal fun resolveDefaultLaunchTarget(gameDir: File, prelistedFiles: List<File>?): File {
        val rawFiles = prelistedFiles ?: gameDir.listFiles()?.filter { it.isFile }.orEmpty()
        for (file in rawFiles) {
            if (!file.name.startsWith(".") && isStandardBootIni(file.name) && isRegularNonSymlink(file)) {
                return gameDir
            }
        }
        val regularFiles = rawFiles.filter { !it.name.startsWith(".") && isRegularNonSymlink(it) }
        val configurations = bootConfigurations(regularFiles, gameDir)
        configurations.firstOrNull()?.ini?.let { return it }
        val scripts = system4ScriptFiles(regularFiles)
        scripts.firstOrNull { it.name.endsWith(".ain", ignoreCase = true) }?.let { return it }
        scripts.firstOrNull()?.let { return it }
        return gameDir
    }

    @JvmStatic
    fun resolveLaunchTarget(gameDir: File, selectedEntry: String?): File =
        resolveLaunchTarget(gameDir, selectedEntry, prelistedFiles = null)

    internal fun resolveLaunchTarget(gameDir: File, selectedEntry: String?, prelistedFiles: List<File>?): File {
        if (!selectedEntry.isNullOrBlank() && selectedEntry in listEntries(gameDir)) {
            return File(gameDir, selectedEntry)
        }
        return resolveDefaultLaunchTarget(gameDir, prelistedFiles)
    }

    @JvmStatic
    fun resolveLaunchTarget(context: Context, gameDir: File): File =
        resolveLaunchTarget(gameDir, getSelectedEntry(context, gameDir), prelistedFiles = null)

    internal fun resolveLaunchTarget(context: Context, gameDir: File, prelistedFiles: List<File>?): File =
        resolveLaunchTarget(gameDir, getSelectedEntry(context, gameDir), prelistedFiles)

    @JvmStatic
    fun resolveIniForSaveFolder(gameDir: File, target: File): File? {
        if (canonicalOrAbsolute(target) == canonicalOrAbsolute(gameDir)) {
            return resolveLaunchIniFile(gameDir).takeIf { it.isFile }
        }
        val lower = target.name.lowercase(Locale.ROOT)
        return if ((lower.endsWith(".ini") || lower == "alicestart.chs") && isRegularNonSymlink(target)) {
            target
        } else {
            null
        }
    }

    private fun prefKey(gameDir: File): String = KEY_BOOT_ENTRY_PREFIX + gameDir.absolutePath

    @JvmStatic
    fun getSelectedEntry(context: Context, gameDir: File): String {
        return context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(prefKey(gameDir), null)
            .orEmpty()
    }

    @JvmStatic
    fun setSelectedEntry(context: Context, gameDir: File, entry: String?) {
        val editor = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE).edit()
        val key = prefKey(gameDir)
        if (entry.isNullOrBlank()) {
            editor.remove(key)
        } else {
            editor.putString(key, entry)
        }
        editor.apply()
    }

    @JvmStatic
    fun clearSelectedEntry(context: Context, gameDir: File) {
        setSelectedEntry(context, gameDir, null)
    }
}
