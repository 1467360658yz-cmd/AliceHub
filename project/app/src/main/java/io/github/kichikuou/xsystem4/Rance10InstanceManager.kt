package io.github.kichikuou.xsystem4

import android.os.StatFs
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.util.Locale
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap

/**
 * Pure, atomic directory cloning helpers for creating additional game instances
 * (Rance 10, Sengoku Rance) so players can keep vanilla and multiple MOD versions
 * side by side with isolated saves.
 */
object Rance10InstanceManager {
    const val CLONE_STAGING_PREFIX = ".clone_rance10_"
    private const val FREE_SPACE_HEADROOM_BYTES = 64L * 1024L * 1024L
    private const val COPY_BUFFER_BYTES = 256 * 1024
    private const val MAX_DIR_NAME_LENGTH = 80
    private val activeStagingPaths: MutableSet<String> = ConcurrentHashMap.newKeySet()

    private fun canonicalKey(file: File): String =
        runCatching { file.canonicalPath }.getOrDefault(file.absolutePath)

    enum class NameValidationError {
        EMPTY,
        INVALID_CHARS,
        TOO_LONG,
        ALREADY_EXISTS
    }

    data class NameValidationResult(
        val sanitizedName: String,
        val error: NameValidationError?
    ) {
        val isValid: Boolean get() = error == null
    }

    data class CopyEntry(
        val sourceFile: File,
        val targetRelPath: String,
        val sizeBytes: Long
    )

    data class CopyPlan(
        val entries: List<CopyEntry>,
        val totalBytes: Long,
        val cleanVanilla: Boolean
    ) {
        val fileCount: Int get() = entries.size
    }

    @JvmOverloads
    fun suggestNextDirName(
        parentDir: File,
        basePrefix: String = "Rance10",
        extraUsedNames: Collection<String> = emptyList()
    ): String {
        val existingLower = existingEntryNamesLower(parentDir, extraUsedNames)
        val dsrSuffixLower = Item.DAISENGOKU_SAVE_DIR_SUFFIX.lowercase(Locale.ROOT)
        var suffix = 1
        while (suffix < 10_000) {
            val candidate = "$basePrefix-$suffix"
            val candidateLower = candidate.lowercase(Locale.ROOT)
            if (!existingLower.contains(candidateLower) && !existingLower.contains("$candidateLower$dsrSuffixLower")) {
                return candidate
            }
            suffix++
        }
        return "$basePrefix-${System.currentTimeMillis()}"
    }

    @JvmOverloads
    fun validateDirName(
        parentDir: File,
        rawName: String,
        extraUsedNames: Collection<String> = emptyList()
    ): NameValidationResult {
        val trimmed = rawName.trim()
        if (trimmed.isEmpty()) {
            return NameValidationResult(trimmed, NameValidationError.EMPTY)
        }
        if (trimmed.length > MAX_DIR_NAME_LENGTH) {
            return NameValidationResult(trimmed, NameValidationError.TOO_LONG)
        }
        if (trimmed == "." || trimmed == ".." || trimmed.startsWith(".")) {
            return NameValidationResult(trimmed, NameValidationError.INVALID_CHARS)
        }
        val forbidden = charArrayOf('/', '\\', ':', '*', '?', '"', '<', '>', '|')
        if (trimmed.any { it.code < 0x20 || it in forbidden }) {
            return NameValidationResult(trimmed, NameValidationError.INVALID_CHARS)
        }
        val dsrSuffixLower = Item.DAISENGOKU_SAVE_DIR_SUFFIX.lowercase(Locale.ROOT)
        val trimmedLower = trimmed.lowercase(Locale.ROOT)
        if (trimmedLower.endsWith(dsrSuffixLower)) {
            return NameValidationResult(trimmed, NameValidationError.INVALID_CHARS)
        }
        val existingLower = existingEntryNamesLower(parentDir, extraUsedNames)
        if (existingLower.contains(trimmedLower) || existingLower.contains("$trimmedLower$dsrSuffixLower")) {
            return NameValidationResult(trimmed, NameValidationError.ALREADY_EXISTS)
        }
        return NameValidationResult(trimmed, null)
    }

    private fun existingEntryNamesLower(
        parentDir: File,
        extraUsedNames: Collection<String> = emptyList()
    ): Set<String> {
        val result = HashSet<String>()
        parentDir.listFiles()?.forEach { result.add(it.name.lowercase(Locale.ROOT)) }
        for (name in extraUsedNames) {
            val trimmed = name.trim()
            if (trimmed.isNotEmpty()) {
                result.add(trimmed.lowercase(Locale.ROOT))
            }
        }
        return result
    }

    private fun isTransientFile(name: String): Boolean {
        val lower = name.lowercase(Locale.ROOT)
        return lower == "crash.log" ||
            lower == "crash_history.log" ||
            lower == AppStorage.NOMEDIA ||
            name.endsWith(".vanilla.bak.tmp") ||
            (name.startsWith(".mod_apply_") && name.endsWith(".tmp")) ||
            (name.startsWith(".restore_") && name.endsWith(".tmp")) ||
            name == "${Item.NON_VANILLA_BASELINE_MARKER}.tmp"
    }

    private fun isKnownModOnlyRelPath(relLower: String): Boolean {
        if (relLower.startsWith("nspicdsr/")) return true
        val base = relLower.substringAfterLast('/')
        return base == "daisengoku.ain" ||
            base == "daisengokugm.ald" ||
            base == "daisengokubm.ald" ||
            base == "rance7gm.ald" ||
            base == "alicecngm.ald" ||
            (base.endsWith("gm.ald") && (base.contains("愴崙") || base.contains("戦国") || base.contains("战国") || base.contains("sengoku"))) ||
            (base.startsWith("rance10modcg") && base.endsWith(".afa")) ||
            (base.startsWith("rance10modflat") && base.endsWith(".afa")) ||
            base == "rance10amsicons.afa" ||
            (base.startsWith("rance10cgbfyy") && base.endsWith(".afa")) ||
            (base.startsWith("rance10flatbfyy") && base.endsWith(".afa")) ||
            base == "作弊码.txt"
    }

    private fun readIniCodeNameLower(iniFile: File): String? {
        if (!iniFile.isFile) return null
        val codeName = runCatching { System40Ini.parse(iniFile).codeName }.getOrNull()
            ?.trim()
            ?.replace('\\', '/')
            ?.takeIf { it.isNotEmpty() }
            ?: return null
        return codeName.lowercase(Locale.ROOT)
    }

    private fun collectCleanVanillaEntries(sourceDir: File): List<CopyEntry>? {
        if (!sourceDir.isDirectory || !Item.canRestoreVanillaDir(sourceDir)) {
            return null
        }
        val modAddedPathsLower = HashSet<String>()
        val bakTargetPathsLower = HashSet<String>()

        val manifestFile = File(sourceDir, ".mod_installed_files.txt")
        if (manifestFile.isFile) {
            runCatching {
                for (line in manifestFile.readLines()) {
                    val rel = line.trim().replace('\\', '/')
                    if (rel.isNotEmpty() && !rel.startsWith("/") && !rel.contains("..")) {
                        modAddedPathsLower.add(rel.lowercase(Locale.ROOT))
                    }
                }
            }
        }

        // Single walkTopDown pass: collect backups, candidate normal files, and top-level files.
        val bakEntries = ArrayList<CopyEntry>()
        val normalFiles = ArrayList<Triple<File, String, String>>() // (file, rel, relLower)
        val topFiles = ArrayList<File>()
        val metaLower = InstalledModInfo.META_FILE_NAME.lowercase(Locale.ROOT)
        val nonVanillaLower = Item.NON_VANILLA_BASELINE_MARKER.lowercase(Locale.ROOT)

        for (f in sourceDir.walkTopDown()) {
            if (!f.isFile) continue
            if (f.parentFile == sourceDir) {
                topFiles.add(f)
            }
            if (isTransientFile(f.name)) continue
            val rel = f.relativeTo(sourceDir).path.replace('\\', '/')
            val relLower = rel.lowercase(Locale.ROOT)

            if (relLower == metaLower ||
                relLower == ".mod_installed_files.txt" ||
                relLower == nonVanillaLower
            ) {
                continue
            }
            if (f.name.endsWith(".vanilla.bak")) {
                val targetRel = rel.removeSuffix(".vanilla.bak")
                bakTargetPathsLower.add(targetRel.lowercase(Locale.ROOT))
                bakEntries.add(CopyEntry(f, targetRel, f.length().coerceAtLeast(0L)))
            } else {
                normalFiles.add(Triple(f, rel, relLower))
            }
        }

        val entries = ArrayList<CopyEntry>(bakEntries.size + normalFiles.size)
        val survivingRelLower = HashSet<String>((bakEntries.size + normalFiles.size) * 2)
        for (bak in bakEntries) {
            entries.add(bak)
            survivingRelLower.add(bak.targetRelPath.lowercase(Locale.ROOT))
        }
        for ((f, rel, relLower) in normalFiles) {
            if (bakTargetPathsLower.contains(relLower)) {
                // Replaced by MOD; its sibling .vanilla.bak will be copied into this path instead.
                continue
            }
            if (modAddedPathsLower.contains(relLower)) {
                // Added purely by MOD with no vanilla counterpart.
                continue
            }
            if (relLower == "asratest.ini") {
                // Mirrors restoreVanillaFromModDir: drop MOD-created AsraTest.ini unless backed up.
                continue
            }
            if (isKnownModOnlyRelPath(relLower)) {
                // Un-journaled MOD-only file would survive restoration; clean vanilla clone is unsafe.
                return null
            }
            val sz = f.length().coerceAtLeast(0L)
            entries.add(CopyEntry(f, rel, sz))
            survivingRelLower.add(relLower)
        }

        // If a backed-up INI switches CodeName back to a different vanilla script, ensure the
        // MOD's alternate script did not survive un-journaled in the clean copy.
        val survivingRepairedLower = survivingRelLower.mapTo(HashSet()) {
            ArchiveExtractor.repairSjisAsGbkMojibake(it).lowercase(Locale.ROOT)
        }
        for (iniName in listOf("System40.ini", "AliceStart.ini")) {
            val activeIni = topFiles.firstOrNull { it.name.equals(iniName, ignoreCase = true) } ?: continue
            val backupIni = topFiles.firstOrNull { it.name.equals("$iniName.vanilla.bak", ignoreCase = true) } ?: continue
            val modCodeName = readIniCodeNameLower(activeIni) ?: continue
            val modCodeRepaired = ArchiveExtractor.repairSjisAsGbkMojibake(modCodeName).lowercase(Locale.ROOT)
            val vanillaCodeName = readIniCodeNameLower(backupIni)
            val vanillaCodeRepaired = vanillaCodeName?.let {
                ArchiveExtractor.repairSjisAsGbkMojibake(it).lowercase(Locale.ROOT)
            }
            if (modCodeName != vanillaCodeName && modCodeRepaired != vanillaCodeRepaired &&
                !bakTargetPathsLower.contains(modCodeName) &&
                (survivingRelLower.contains(modCodeName) || survivingRepairedLower.contains(modCodeRepaired))
            ) {
                return null
            }
        }
        return entries
    }

    data class ClonePreview(
        val canRestoreCleanVanilla: Boolean,
        val totalBytes: Long
    )

    /**
     * Computes both clean-vanilla clone capability and estimated copy size in a single pass
     * for background preview rendering (avoids running collectCleanVanillaEntries twice).
     */
    fun computeClonePreview(sourceDir: File, hasMod: Boolean, wantCleanVanilla: Boolean): ClonePreview {
        if (!sourceDir.isDirectory) {
            return ClonePreview(canRestoreCleanVanilla = false, totalBytes = 0L)
        }
        if (hasMod) {
            val cleanEntries = collectCleanVanillaEntries(sourceDir)
            val canRestore = cleanEntries != null
            if (canRestore && wantCleanVanilla) {
                return ClonePreview(
                    canRestoreCleanVanilla = true,
                    totalBytes = cleanEntries!!.sumOf { it.sizeBytes }
                )
            }
            return ClonePreview(
                canRestoreCleanVanilla = canRestore,
                totalBytes = planCopy(sourceDir, cleanVanilla = false).totalBytes
            )
        }
        return ClonePreview(
            canRestoreCleanVanilla = false,
            totalBytes = planCopy(sourceDir, cleanVanilla = false).totalBytes
        )
    }

    /**
     * Returns true only when [sourceDir] can be cleanly restored to vanilla without leaving
     * un-journaled MOD-only archives or alternate MOD boot scripts behind.
     */
    fun canCloneCleanVanilla(sourceDir: File): Boolean =
        collectCleanVanillaEntries(sourceDir) != null

    /**
     * Builds the exact file copy list for cloning [sourceDir].
     *
     * When [cleanVanilla] is true and [sourceDir] can be cleanly restored to vanilla, MOD-only files
     * listed in `.mod_installed_files.txt` (without `.vanilla.bak`) are skipped completely and
     * `<file>.vanilla.bak` entries are mapped directly to `<file>` in the destination — avoiding
     * wasted disk I/O and temporary space for large MOD archives.
     */
    fun planCopy(sourceDir: File, cleanVanilla: Boolean): CopyPlan {
        if (!sourceDir.isDirectory) {
            return CopyPlan(emptyList(), 0L, cleanVanilla = false)
        }
        if (cleanVanilla) {
            val cleanEntries = collectCleanVanillaEntries(sourceDir)
            if (cleanEntries != null) {
                val sorted = cleanEntries.sortedBy { it.targetRelPath }
                val totalBytes = sorted.sumOf { it.sizeBytes }
                return CopyPlan(sorted, totalBytes, cleanVanilla = true)
            }
        }

        val entries = ArrayList<CopyEntry>()
        var totalBytes = 0L
        for (f in sourceDir.walkTopDown()) {
            if (!f.isFile) continue
            if (isTransientFile(f.name)) continue
            val rel = f.relativeTo(sourceDir).path.replace('\\', '/')
            val sz = f.length().coerceAtLeast(0L)
            entries.add(CopyEntry(f, rel, sz))
            totalBytes += sz
        }
        entries.sortBy { it.targetRelPath }
        return CopyPlan(entries, totalBytes, cleanVanilla = false)
    }

    fun cleanupStaleCloneStaging(parentDir: File) {
        val children = parentDir.listFiles() ?: return
        for (child in children) {
            if (child.isDirectory && child.name.startsWith(CLONE_STAGING_PREFIX)) {
                if (canonicalKey(child) in activeStagingPaths) {
                    continue
                }
                runCatching { child.deleteRecursively() }
            }
        }
    }

    @JvmOverloads
    fun executeCopy(
        plan: CopyPlan,
        parentDir: File,
        targetDirName: String,
        availableBytesOverride: Long? = null,
        onStagingDirCreated: ((File) -> Unit)? = null,
        checkCancelled: () -> Unit = {},
        onProgress: (doneBytes: Long, totalBytes: Long, currentFile: String) -> Unit = { _, _, _ -> },
        extraUsedNames: Collection<String> = emptyList(),
        onFinalDirCommitted: ((File) -> Unit)? = null
    ): File {
        val validation = validateDirName(parentDir, targetDirName, extraUsedNames)
        if (!validation.isValid) {
            throw IOException("Invalid target directory name: $targetDirName (${validation.error})")
        }
        if (plan.entries.isEmpty()) {
            throw IOException("Nothing to copy")
        }
        parentDir.mkdirs()
        val availBytes = availableBytesOverride ?: runCatching {
            StatFs(parentDir.absolutePath).availableBytes
        }.getOrDefault(Long.MAX_VALUE)
        if (availBytes < plan.totalBytes + FREE_SPACE_HEADROOM_BYTES) {
            throw GameList.InstallFailureException(R.string.hub_create_instance_no_space)
        }

        val finalDir = File(parentDir, validation.sanitizedName)
        val stagingDir = File(parentDir, "$CLONE_STAGING_PREFIX${UUID.randomUUID().toString().take(8)}")
        val stagingKey = canonicalKey(stagingDir)
        activeStagingPaths.add(stagingKey)
        var committed = false
        try {
            if (!stagingDir.mkdirs()) {
                throw IOException("Failed to create staging directory: $stagingDir")
            }
            // Re-register with canonical path after directory creation (resolves any symlinks).
            val liveStagingKey = canonicalKey(stagingDir)
            if (liveStagingKey != stagingKey) {
                activeStagingPaths.add(liveStagingKey)
            }
            onStagingDirCreated?.invoke(stagingDir)
            val markSubdirsWithNoMedia = File(stagingDir, AppStorage.NOMEDIA).isFile
            val markedSubdirs = if (markSubdirsWithNoMedia) hashSetOf(stagingDir) else null

            var doneBytes = 0L
            val buf = ByteArray(COPY_BUFFER_BYTES)
            val total = plan.totalBytes.coerceAtLeast(1L)
            for (entry in plan.entries) {
                checkCancelled()
                val dst = File(stagingDir, entry.targetRelPath)
                val dstParent = dst.parentFile
                dstParent?.mkdirs()
                if (markedSubdirs != null && dstParent != null && markedSubdirs.add(dstParent)) {
                    AppStorage.ensureNoMediaAncestors(dstParent, stagingDir)
                }
                var written = 0L
                FileInputStream(entry.sourceFile).use { input ->
                    FileOutputStream(dst, false).use { output ->
                        while (true) {
                            checkCancelled()
                            val n = input.read(buf)
                            if (n < 0) break
                            if (n > 0) {
                                output.write(buf, 0, n)
                                written += n
                                doneBytes += n
                                onProgress(doneBytes, total, entry.targetRelPath)
                            }
                        }
                        output.fd.sync()
                    }
                }
                if (written != entry.sizeBytes) {
                    throw IOException("Short copy for ${entry.targetRelPath}: $written != ${entry.sizeBytes}")
                }
            }
            checkCancelled()
            if (existingEntryNamesLower(parentDir, extraUsedNames).contains(validation.sanitizedName.lowercase(Locale.ROOT))) {
                throw IOException("Target directory already exists: ${validation.sanitizedName}")
            }
            if (!stagingDir.renameTo(finalDir) || !finalDir.isDirectory) {
                throw IOException("Failed to finalize cloned directory: ${finalDir.name}")
            }
            committed = true
            onFinalDirCommitted?.invoke(finalDir)
            checkCancelled()
            return finalDir
        } catch (t: Throwable) {
            runCatching { stagingDir.deleteRecursively() }
            if (committed) {
                runCatching { finalDir.deleteRecursively() }
            }
            throw t
        } finally {
            activeStagingPaths.remove(stagingKey)
            activeStagingPaths.remove(canonicalKey(stagingDir))
        }
    }
}
