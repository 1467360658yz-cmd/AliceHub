package io.github.kichikuou.xsystem4

import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.storage.StorageManager
import android.os.storage.StorageVolume
import android.provider.DocumentsContract
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.security.MessageDigest
import java.util.Locale

enum class LinkedEntryType(val wire: String) {
    GAME("game"),
    LIBRARY("library");

    companion object {
        fun fromWire(value: String?): LinkedEntryType =
            if (value.equals(LIBRARY.wire, ignoreCase = true)) LIBRARY else GAME
    }
}

data class LinkedPathEntry(
    val path: String,
    val type: LinkedEntryType,
    val addedAtMs: Long = 0L
)

data class MountedStorageRoot(
    val label: String,
    val root: File,
    val isRemovable: Boolean,
    val uuid: String?
)

enum class LinkError {
    NOT_FOUND,
    NOT_READABLE,
    ALREADY_MANAGED,
    WRONG_GAME,
    NO_GAME_FOUND
}

sealed class LinkInspectResult {
    data class SingleGame(val gameDir: File) : LinkInspectResult()
    data class LibraryFolder(val libraryDir: File, val detectedGames: List<File>) : LinkInspectResult()
    data class ScopedMultipleGames(val matchedGames: List<File>) : LinkInspectResult()
    data class Failure(val reason: LinkError) : LinkInspectResult()
}

data class LinkApplyResult(
    val addedGames: List<File>,
    val libraryAdded: Boolean,
    val alreadyLinked: Boolean,
    val error: LinkError? = null
)

/**
 * Manages externally linked game directories and game library folders (including removable
 * TF / microSD cards and USB storage) so games can be loaded and launched directly from their
 * existing paths without copying files into AliceHub's managed storage.
 *
 * Safety invariant: linked directories are owned by the user. AliceHub must NEVER delete them
 * when unlinking and must never write metadata/cache files (`.nomedia`, `.xsystem4.ico`,
 * `.xsystem4`, staging temps) into linked directories during discovery or launch.
 */
object LinkedGameStorage {
    private const val TAG = "LinkedGameStorage"
    private const val PREFS_NAME = "alicehub_linked_games"
    private const val KEY_ENTRIES = "entries_json"
    private const val KEY_EXCLUDED = "excluded_paths_json"
    private const val KEY_SAVE_DIR_MAP = "save_dir_map_json"
    private const val ICON_CACHE_DIR = "linked_icons"

    private val prefsLock = Any()

    private fun prefs(context: Context) =
        context.applicationContext.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    @JvmStatic
    fun normalizePath(file: File): String {
        val raw = try {
            file.canonicalPath
        } catch (_: IOException) {
            file.absolutePath
        }
        return normalizePathString(raw)
    }

    @JvmStatic
    fun normalizePathString(raw: String): String {
        val trimmed = raw.trim()
        if (trimmed.length <= 1) return trimmed
        return trimmed.trimEnd('/', '\\')
    }

    internal fun shortPathHash(normalizedPath: String): String {
        val digest = MessageDigest.getInstance("SHA-256")
            .digest(normalizedPath.toByteArray(Charsets.UTF_8))
        val sb = StringBuilder(8)
        for (i in 0 until 4) {
            sb.append(String.format(Locale.US, "%02x", digest[i]))
        }
        return sb.toString()
    }

    @JvmStatic
    fun isDetectedGameDir(dir: File): Boolean {
        if (!dir.isDirectory) return false
        val children = dir.listFiles() ?: return false
        return isDetectedGameDirFromChildren(dir, children)
    }

    internal fun isDetectedGameDirFromChildren(dir: File, children: Array<out File>): Boolean {
        val files = children.filter { it.isFile }
        val fileNames = files.map { it.name }
        return GameCatalog.isSystem3xGameFiles(fileNames) || isSystem4GameRoot(dir, files)
    }

    @JvmStatic
    fun isInsideManagedRoots(context: Context, dir: File, managedRoots: List<File> = AppStorage.gameScanRoots(context)): Boolean {
        val target = normalizePath(dir)
        for (root in managedRoots) {
            val rootPath = normalizePath(root)
            if (rootPath.isEmpty()) continue
            if (target == rootPath || target.startsWith(rootPath + File.separator)) {
                return true
            }
        }
        return false
    }

    @JvmStatic
    fun isChildOf(child: File, parent: File): Boolean {
        val childPath = normalizePath(child)
        val parentPath = normalizePath(parent)
        if (parentPath.isEmpty()) return false
        return childPath.startsWith(parentPath + File.separator)
    }

    @JvmStatic
    fun getEntries(context: Context): List<LinkedPathEntry> = synchronized(prefsLock) {
        readEntriesLocked(context)
    }

    private fun readEntriesLocked(context: Context): MutableList<LinkedPathEntry> {
        val raw = prefs(context).getString(KEY_ENTRIES, null) ?: return mutableListOf()
        val out = mutableListOf<LinkedPathEntry>()
        try {
            val arr = JSONArray(raw)
            val seen = HashSet<String>()
            for (i in 0 until arr.length()) {
                val obj = arr.optJSONObject(i) ?: continue
                val path = normalizePathString(obj.optString("path", ""))
                if (path.isEmpty() || !path.startsWith("/")) continue
                val type = LinkedEntryType.fromWire(obj.optString("type", LinkedEntryType.GAME.wire))
                val key = "${type.wire}:$path"
                if (seen.add(key)) {
                    out.add(
                        LinkedPathEntry(
                            path = path,
                            type = type,
                            addedAtMs = obj.optLong("addedAt", 0L)
                        )
                    )
                }
            }
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to parse linked game entries", t)
        }
        return out
    }

    private val linkedStateGeneration = java.util.concurrent.atomic.AtomicLong(0L)

    internal fun stateGeneration(): Long = linkedStateGeneration.get()

    private fun writeEntriesLocked(context: Context, entries: List<LinkedPathEntry>) {
        val arr = JSONArray()
        for (e in entries) {
            arr.put(
                JSONObject()
                    .put("path", e.path)
                    .put("type", e.type.wire)
                    .put("addedAt", e.addedAtMs)
            )
        }
        prefs(context).edit().putString(KEY_ENTRIES, arr.toString()).apply()
        linkedStateGeneration.incrementAndGet()
    }

    @JvmStatic
    fun getExcludedPaths(context: Context): Set<String> = synchronized(prefsLock) {
        readExcludedLocked(context)
    }

    private fun readExcludedLocked(context: Context): LinkedHashSet<String> {
        val raw = prefs(context).getString(KEY_EXCLUDED, null) ?: return LinkedHashSet()
        val out = LinkedHashSet<String>()
        try {
            val arr = JSONArray(raw)
            for (i in 0 until arr.length()) {
                val p = normalizePathString(arr.optString(i, ""))
                if (p.isNotEmpty()) out.add(p)
            }
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to parse excluded linked paths", t)
        }
        return out
    }

    private fun writeExcludedLocked(context: Context, excluded: Set<String>) {
        val arr = JSONArray()
        for (p in excluded) {
            arr.put(p)
        }
        prefs(context).edit().putString(KEY_EXCLUDED, arr.toString()).apply()
        linkedStateGeneration.incrementAndGet()
    }

    private fun readSaveDirMapLocked(context: Context): LinkedHashMap<String, String> {
        val raw = prefs(context).getString(KEY_SAVE_DIR_MAP, null) ?: return LinkedHashMap()
        val out = LinkedHashMap<String, String>()
        try {
            val obj = JSONObject(raw)
            val keys = obj.keys()
            while (keys.hasNext()) {
                val k = keys.next()
                val v = obj.optString(k, "").trim()
                if (k.isNotEmpty() && v.isNotEmpty()) {
                    out[k] = v
                }
            }
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to parse linked save dir map", t)
        }
        return out
    }

    private fun writeSaveDirMapLocked(context: Context, map: Map<String, String>) {
        val obj = JSONObject()
        for ((k, v) in map) {
            obj.put(k, v)
        }
        prefs(context).edit().putString(KEY_SAVE_DIR_MAP, obj.toString()).apply()
        linkedStateGeneration.incrementAndGet()
    }

    /**
     * Returns the case-insensitive directory keys of all save directories claimed by linked games
     * (both persisted allocations and currently linked directories) so subsequent managed game
     * installations (copy, archive, online, or instance clone) pick a distinct directory name
     * instead of colliding with a linked game's saves.
     */
    @JvmStatic
    fun reservedSaveDirKeys(context: Context): Set<String> {
        val keys = LinkedHashSet<String>()
        val activeDirs = resolveLinkedGameDirs(context)
        for (dir in activeDirs) {
            keys.add(AppStorage.gameDirectoryKey(resolveSaveDirBaseName(context, dir)))
        }
        synchronized(prefsLock) {
            for (saveName in readSaveDirMapLocked(context).values) {
                if (saveName.isNotBlank()) {
                    keys.add(AppStorage.gameDirectoryKey(saveName))
                }
            }
        }
        return keys
    }

    @JvmStatic
    fun reservedSaveDirNames(context: Context): Set<String> {
        val names = LinkedHashSet<String>()
        val activeDirs = resolveLinkedGameDirs(context)
        for (dir in activeDirs) {
            names.add(resolveSaveDirBaseName(context, dir))
        }
        synchronized(prefsLock) {
            for (saveName in readSaveDirMapLocked(context).values) {
                if (saveName.isNotBlank()) {
                    names.add(saveName)
                }
            }
        }
        return names
    }

    @JvmStatic
    fun linkedCustomIdSuffix(gameDir: File): String =
        "${gameDir.name}_${shortPathHash(normalizePath(gameDir))}"

    @JvmStatic
    fun clearAllForTest(context: Context) {
        synchronized(prefsLock) {
            prefs(context).edit().clear().apply()
            linkedStateGeneration.incrementAndGet()
        }
    }

    private fun libraryContainsCanonicalChild(libraryDir: File, canonicalChildPath: String): Boolean {
        val libNorm = normalizePath(libraryDir)
        val directParent = File(canonicalChildPath).parentFile?.let { normalizePath(it) }
        if (directParent == libNorm) return true
        if (!libraryDir.isDirectory) return false
        val children = libraryDir.listFiles() ?: return false
        return children.any { !it.name.startsWith(".") && it.isDirectory && normalizePath(it) == canonicalChildPath }
    }

    @JvmStatic
    fun addGameEntry(context: Context, gameDir: File): Boolean = synchronized(prefsLock) {
        val norm = normalizePath(gameDir)
        if (norm.isEmpty()) return@synchronized false
        val entries = readEntriesLocked(context)
        val excluded = readExcludedLocked(context)
        val unexcluded = excluded.remove(norm)
        if (unexcluded) {
            writeExcludedLocked(context, excluded)
        }
        val alreadyDirect = entries.any { it.type == LinkedEntryType.GAME && it.path == norm }
        val coveredByLibrary = entries.any {
            it.type == LinkedEntryType.LIBRARY && libraryContainsCanonicalChild(File(it.path), norm)
        }
        if (alreadyDirect || (coveredByLibrary && !unexcluded)) {
            return@synchronized false
        }
        if (!coveredByLibrary) {
            entries.add(LinkedPathEntry(norm, LinkedEntryType.GAME, System.currentTimeMillis()))
            writeEntriesLocked(context, entries)
        }
        true
    }

    @JvmStatic
    fun addLibraryEntry(context: Context, libraryDir: File): Boolean = synchronized(prefsLock) {
        val norm = normalizePath(libraryDir)
        if (norm.isEmpty()) return@synchronized false
        val canonicalLib = File(norm)
        val entries = readEntriesLocked(context)
        val excluded = readExcludedLocked(context)
        val clearedExcluded = excluded.removeAll { libraryContainsCanonicalChild(canonicalLib, it) }
        if (clearedExcluded) {
            writeExcludedLocked(context, excluded)
        }
        val alreadyExists = entries.any { it.type == LinkedEntryType.LIBRARY && it.path == norm }
        if (alreadyExists) {
            return@synchronized clearedExcluded
        }
        // Drop redundant single-game links that are children (direct or symlinked) of this library folder.
        entries.removeAll { entry ->
            entry.type == LinkedEntryType.GAME && libraryContainsCanonicalChild(canonicalLib, entry.path)
        }
        entries.add(LinkedPathEntry(norm, LinkedEntryType.LIBRARY, System.currentTimeMillis()))
        writeEntriesLocked(context, entries)
        true
    }

    @JvmStatic
    fun removeEntry(context: Context, path: String, type: LinkedEntryType? = null): Boolean = synchronized(prefsLock) {
        val norm = normalizePathString(path)
        val entries = readEntriesLocked(context)
        val removedEntries = entries.filter { it.path == norm && (type == null || it.type == type) }
        if (removedEntries.isEmpty()) return@synchronized false
        entries.removeAll(removedEntries)
        writeEntriesLocked(context, entries)
        if (removedEntries.any { it.type == LinkedEntryType.LIBRARY }) {
            val excluded = readExcludedLocked(context)
            val libDir = File(norm)
            val prefix = norm + File.separator
            if (excluded.removeAll { it.startsWith(prefix) || libraryContainsCanonicalChild(libDir, it) }) {
                writeExcludedLocked(context, excluded)
            }
        }
        true
    }

    /**
     * Unlinks a specific game directory from AliceHub WITHOUT deleting any files on disk.
     * If the game was linked directly, removes that entry. If it came from a linked library
     * folder (including via a symlinked child), adds its canonical path to the library exclusion
     * list so sibling games remain linked.
     */
    @JvmStatic
    fun unlinkGamePath(context: Context, gameDir: File): Boolean = synchronized(prefsLock) {
        val norm = normalizePath(gameDir)
        val entries = readEntriesLocked(context)
        var changed = entries.removeAll { it.type == LinkedEntryType.GAME && it.path == norm }
        if (changed) {
            writeEntriesLocked(context, entries)
        }
        val inLibrary = entries.any {
            it.type == LinkedEntryType.LIBRARY && libraryContainsCanonicalChild(File(it.path), norm)
        }
        if (inLibrary) {
            val excluded = readExcludedLocked(context)
            if (excluded.add(norm)) {
                writeExcludedLocked(context, excluded)
                changed = true
            }
        }
        changed
    }

    internal data class ResolvedLinkedGameDir(
        val dir: File,
        val prelistedChildren: Array<File>?
    )

    /**
     * Resolves all currently mounted and readable linked game directories, deduplicated by
     * canonical path and excluding any directories already inside AliceHub's managed roots.
     */
    @JvmStatic
    @JvmOverloads
    fun resolveLinkedGameDirs(
        context: Context,
        managedRoots: List<File> = AppStorage.gameScanRoots(context)
    ): List<File> = resolveLinkedGameDirsWithChildren(context, managedRoots).map { it.dir }

    /**
     * Same as [resolveLinkedGameDirs], but retains the already-listed directory entries so
     * callers (such as [GameList]) avoid a redundant second [File.listFiles] pass on FUSE/TF cards.
     */
    internal fun resolveLinkedGameDirsWithChildren(
        context: Context,
        managedRoots: List<File> = AppStorage.gameScanRoots(context)
    ): List<ResolvedLinkedGameDir> {
        val entries: List<LinkedPathEntry>
        val excluded: Set<String>
        synchronized(prefsLock) {
            entries = readEntriesLocked(context)
            excluded = readExcludedLocked(context)
        }
        if (entries.isEmpty()) return emptyList()

        val result = ArrayList<ResolvedLinkedGameDir>()
        val seen = HashSet<String>()
        val managedRootNorms = managedRoots.mapNotNull { normalizePath(it).takeIf { p -> p.isNotEmpty() } }
        fun isManagedNorm(normPath: String): Boolean = managedRootNorms.any { rootPath ->
            normPath == rootPath || normPath.startsWith(rootPath + File.separator)
        }
        for (entry in entries) {
            val dir = File(entry.path)
            if (!dir.isDirectory) continue
            when (entry.type) {
                LinkedEntryType.GAME -> {
                    val dirChildren = dir.listFiles() ?: continue
                    val norm = normalizePath(dir)
                    if (norm in seen || isManagedNorm(norm)) continue
                    seen.add(norm)
                    val canonicalDir = File(norm)
                    val reusableChildren = if (canonicalDir.path == dir.path) dirChildren else null
                    result.add(ResolvedLinkedGameDir(canonicalDir, reusableChildren))
                }
                LinkedEntryType.LIBRARY -> {
                    val children = dir.listFiles() ?: continue
                    val sorted = children.sortedBy { it.name.lowercase(Locale.ROOT) }
                    for (child in sorted) {
                        if (child.name.startsWith(".") || !child.isDirectory) continue
                        val norm = normalizePath(child)
                        if (norm in excluded || norm in seen || isManagedNorm(norm)) continue
                        val canonicalChild = File(norm)
                        val childEntries = canonicalChild.listFiles() ?: continue
                        if (!isDetectedGameDirFromChildren(canonicalChild, childEntries)) continue
                        seen.add(norm)
                        result.add(ResolvedLinkedGameDir(canonicalChild, childEntries))
                    }
                }
            }
        }
        return result
    }

    /**
     * Returns a stable, collision-free save directory base name for [gameDir].
     *
     * Managed games inside AliceHub's storage roots always use `gameDir.name` directly.
     * Externally linked games reuse `gameDir.name` when it does not collide with any managed
     * game or another linked game path (so moving a game to a TF card keeps its existing saves!),
     * and otherwise receive a deterministic `<sanitized>_<8hex>` name persisted per canonical path.
     */
    @JvmStatic
    @JvmOverloads
    fun resolveSaveDirBaseName(
        context: Context,
        gameDir: File,
        managedRoots: List<File> = AppStorage.gameScanRoots(context)
    ): String {
        if (isInsideManagedRoots(context, gameDir, managedRoots)) {
            return gameDir.name
        }
        val normPath = normalizePath(gameDir)
        synchronized(prefsLock) {
            val map = readSaveDirMapLocked(context)
            map[normPath]?.let { return it }

            val sanitized = sanitizeSaveDirBaseName(gameDir.name)
            val usedKeys = HashSet<String>()
            for (root in managedRoots) {
                root.listFiles()?.forEach { child ->
                    if (!child.name.startsWith(".") && child.isDirectory) {
                        usedKeys.add(AppStorage.gameDirectoryKey(child.name))
                    }
                }
            }
            for ((otherPath, otherSaveName) in map) {
                if (otherPath != normPath) {
                    usedKeys.add(AppStorage.gameDirectoryKey(otherSaveName))
                }
            }

            val allocated = if (AppStorage.gameDirectoryKey(sanitized) !in usedKeys) {
                sanitized
            } else {
                val hash = shortPathHash(normPath)
                var candidate = "${sanitized}_$hash"
                var suffix = 2
                while (AppStorage.gameDirectoryKey(candidate) in usedKeys) {
                    candidate = "${sanitized}_${hash}_$suffix"
                    suffix++
                }
                candidate
            }
            map[normPath] = allocated
            writeSaveDirMapLocked(context, map)
            return allocated
        }
    }

    internal fun sanitizeSaveDirBaseName(rawName: String): String {
        val cleaned = rawName
            .replace(Regex("[\\\\/:*?\"<>|\\x00-\\x1F]"), "_")
            .trim()
            .trimStart('.', ' ', '\t')
            .trimEnd(' ', '.')
        return if (cleaned.isEmpty() || cleaned == "." || cleaned == "..") "linked_game" else cleaned
    }

    /**
     * Inspects [dir] to determine whether it is a single game folder, a 1-level wrapper containing
     * a single game, or a library folder holding multiple games.
     */
    @JvmStatic
    @JvmOverloads
    fun inspectLinkTarget(
        context: Context,
        dir: File,
        expectedAinName: String? = null,
        targetGameId: String? = null,
        managedRoots: List<File> = AppStorage.gameScanRoots(context)
    ): LinkInspectResult {
        if (!dir.exists() || !dir.isDirectory) {
            return LinkInspectResult.Failure(LinkError.NOT_FOUND)
        }
        val canonicalDir = File(normalizePath(dir))
        val entries = canonicalDir.listFiles()
            ?: return LinkInspectResult.Failure(LinkError.NOT_READABLE)
        if (isInsideManagedRoots(context, canonicalDir, managedRoots)) {
            return LinkInspectResult.Failure(LinkError.ALREADY_MANAGED)
        }

        if (isDetectedGameDir(canonicalDir)) {
            if (targetGameId != null && !GameCatalog.validateImportedGameDir(canonicalDir, expectedAinName, targetGameId)) {
                return LinkInspectResult.Failure(LinkError.WRONG_GAME)
            }
            return LinkInspectResult.SingleGame(canonicalDir)
        }

        val childDirs = entries
            .filter { !it.name.startsWith(".") && it.isDirectory }
            .map { File(normalizePath(it)) }
            .sortedBy { it.name.lowercase(Locale.ROOT) }
        val directGames = childDirs.filter {
            !isInsideManagedRoots(context, it, managedRoots) &&
                it.listFiles() != null &&
                isDetectedGameDir(it)
        }

        if (targetGameId != null) {
            if (directGames.isNotEmpty()) {
                val matched = directGames.filter {
                    GameCatalog.validateImportedGameDir(it, expectedAinName, targetGameId)
                }
                return when {
                    matched.size == 1 -> LinkInspectResult.SingleGame(matched[0])
                    matched.size > 1 -> LinkInspectResult.ScopedMultipleGames(matched)
                    else -> LinkInspectResult.Failure(LinkError.WRONG_GAME)
                }
            }
            // Check 1-level wrapper (e.g. ArchiveFolder/GameSubfolder/RealGameDir)
            if (childDirs.size == 1) {
                val grandChildren = childDirs[0].listFiles().orEmpty()
                    .filter { !it.name.startsWith(".") && it.isDirectory && it.listFiles() != null && isDetectedGameDir(it) }
                    .map { File(normalizePath(it)) }
                    .filterNot { isInsideManagedRoots(context, it, managedRoots) }
                if (grandChildren.isNotEmpty()) {
                    val matched = grandChildren.filter {
                        GameCatalog.validateImportedGameDir(it, expectedAinName, targetGameId)
                    }
                    return when {
                        matched.size == 1 -> LinkInspectResult.SingleGame(matched[0])
                        matched.size > 1 -> LinkInspectResult.ScopedMultipleGames(matched)
                        else -> LinkInspectResult.Failure(LinkError.WRONG_GAME)
                    }
                }
            }
            return LinkInspectResult.Failure(LinkError.NO_GAME_FOUND)
        }

        if (directGames.size == 1 && childDirs.size == 1) {
            // Pure single-game wrapper folder: link the actual game directory directly.
            return LinkInspectResult.SingleGame(directGames[0])
        }
        if (directGames.isNotEmpty()) {
            return LinkInspectResult.LibraryFolder(canonicalDir, directGames)
        }
        if (childDirs.size == 1) {
            val wrapperSub = childDirs[0]
            val grandChildren = wrapperSub.listFiles().orEmpty()
                .filter { !it.name.startsWith(".") && it.isDirectory && it.listFiles() != null && isDetectedGameDir(it) }
                .map { File(normalizePath(it)) }
                .filterNot { isInsideManagedRoots(context, it, managedRoots) }
                .sortedBy { it.name.lowercase(Locale.ROOT) }
            if (grandChildren.size == 1) {
                return LinkInspectResult.SingleGame(grandChildren[0])
            }
            if (grandChildren.size > 1) {
                return LinkInspectResult.LibraryFolder(wrapperSub, grandChildren)
            }
        }
        return LinkInspectResult.Failure(LinkError.NO_GAME_FOUND)
    }

    @JvmStatic
    @JvmOverloads
    fun linkDirectory(
        context: Context,
        dir: File,
        expectedAinName: String? = null,
        targetGameId: String? = null,
        managedRoots: List<File> = AppStorage.gameScanRoots(context)
    ): LinkApplyResult {
        return when (val inspected = inspectLinkTarget(context, dir, expectedAinName, targetGameId, managedRoots)) {
            is LinkInspectResult.Failure -> LinkApplyResult(
                addedGames = emptyList(),
                libraryAdded = false,
                alreadyLinked = false,
                error = inspected.reason
            )
            is LinkInspectResult.SingleGame -> {
                val added = addGameEntry(context, inspected.gameDir)
                LinkApplyResult(
                    addedGames = listOf(inspected.gameDir),
                    libraryAdded = false,
                    alreadyLinked = !added
                )
            }
            is LinkInspectResult.LibraryFolder -> {
                val added = addLibraryEntry(context, inspected.libraryDir)
                LinkApplyResult(
                    addedGames = inspected.detectedGames,
                    libraryAdded = true,
                    alreadyLinked = !added
                )
            }
            is LinkInspectResult.ScopedMultipleGames -> {
                val newlyAdded = ArrayList<File>()
                for (g in inspected.matchedGames) {
                    if (addGameEntry(context, g)) {
                        newlyAdded.add(g)
                    }
                }
                LinkApplyResult(
                    addedGames = if (newlyAdded.isNotEmpty()) newlyAdded else inspected.matchedGames,
                    libraryAdded = false,
                    alreadyLinked = newlyAdded.isEmpty()
                )
            }
        }
    }

    /**
     * Resolves a SAF directory tree URI (from `ACTION_OPEN_DOCUMENT_TREE`) or `file://` URI
     * into a real POSIX filesystem [File], supporting both primary internal storage (`primary:`)
     * and external TF/microSD cards / USB OTG volumes (`<UUID>:`).
     */
    @JvmStatic
    @JvmOverloads
    fun resolveTreeUriToFile(
        context: Context,
        uri: Uri,
        primaryRootOverride: File? = null,
        volumeRootsOverride: Map<String, File>? = null
    ): File? {
        if (uri.scheme.equals("file", ignoreCase = true)) {
            val p = uri.path?.takeIf { it.isNotBlank() } ?: return null
            return File(p)
        }
        val authority = uri.authority ?: return null
        val docId = try {
            DocumentsContract.getTreeDocumentId(uri)
        } catch (_: Throwable) {
            try {
                DocumentsContract.getDocumentId(uri)
            } catch (_: Throwable) {
                null
            }
        } ?: return null

        return resolveDocumentIdToFile(
            context = context,
            authority = authority,
            docId = docId,
            primaryRootOverride = primaryRootOverride,
            volumeRootsOverride = volumeRootsOverride
        )
    }

    @JvmStatic
    @JvmOverloads
    fun resolveDocumentIdToFile(
        context: Context,
        authority: String,
        docId: String,
        primaryRootOverride: File? = null,
        volumeRootsOverride: Map<String, File>? = null
    ): File? {
        if (docId.isBlank() || docId.indexOf('\u0000') >= 0) return null
        if (docId.startsWith("raw:")) {
            val rawPath = docId.removePrefix("raw:")
            return rawPath.takeIf { it.startsWith("/") }?.let { File(it) }
        }
        if (authority != "com.android.externalstorage.documents") {
            return null
        }
        if (docId.startsWith("/")) {
            return File(docId)
        }
        val colonIdx = docId.indexOf(':')
        val volumeId = if (colonIdx >= 0) docId.substring(0, colonIdx) else docId
        val relPath = if (colonIdx >= 0) docId.substring(colonIdx + 1) else ""
        if (volumeId.isEmpty()) return null

        val primaryRoot = primaryRootOverride ?: Environment.getExternalStorageDirectory()
        return when {
            volumeId.equals("primary", ignoreCase = true) -> resolveSafeChild(primaryRoot, relPath)
            volumeId.equals("home", ignoreCase = true) -> {
                val docsRoot = File(primaryRoot, Environment.DIRECTORY_DOCUMENTS)
                resolveSafeChild(docsRoot, relPath)
            }
            else -> {
                val volumeRoot = findExternalVolumeRoot(context, volumeId, volumeRootsOverride) ?: return null
                resolveSafeChild(volumeRoot, relPath)
            }
        }
    }

    internal fun resolveSafeChild(root: File, relativePath: String): File? {
        if (relativePath.indexOf('\u0000') >= 0) return null
        val trimmed = relativePath.trim('/').trim('\\')
        if (trimmed.isEmpty()) return root
        val segments = trimmed.split('/', '\\')
        var cur = root
        for (seg in segments) {
            if (seg.isEmpty() || seg == ".") continue
            if (seg == "..") return null
            cur = File(cur, seg)
        }
        val rootNorm = normalizePath(root)
        val curNorm = normalizePath(cur)
        if (curNorm != rootNorm && !curNorm.startsWith(rootNorm + File.separator)) {
            return null
        }
        return cur
    }

    private fun findExternalVolumeRoot(
        context: Context,
        volumeId: String,
        volumeRootsOverride: Map<String, File>?
    ): File? {
        if (volumeId.contains('/') || volumeId.contains('\\') || volumeId == "." || volumeId == "..") {
            return null
        }
        val roots = volumeRootsOverride ?: discoverExternalVolumeRoots(context)
        roots.entries.firstOrNull { it.key.equals(volumeId, ignoreCase = true) }?.let { return it.value }

        val standardCandidates = listOf(
            File("/storage", volumeId),
            File("/mnt/media_rw", volumeId),
            File("/mnt/runtime/full", volumeId),
            File("/mnt/runtime/read", volumeId)
        )
        standardCandidates.firstOrNull { it.isDirectory }?.let { return it }

        // If the volume mount root itself is not readable yet (e.g., before MANAGE_EXTERNAL_STORAGE),
        // return /storage/<volumeId> when /storage exists so the caller can prompt for storage access
        // rather than reporting an unparseable URI.
        val defaultMount = File("/storage", volumeId)
        return if (volumeRootsOverride == null && File("/storage").isDirectory) defaultMount else null
    }

    internal fun discoverExternalVolumeRoots(context: Context): Map<String, File> {
        val map = LinkedHashMap<String, File>()

        // 1. StorageManager.storageVolumes (API 30+ directory API, API 24-29 reflection fallback)
        try {
            val sm = context.getSystemService(Context.STORAGE_SERVICE) as? StorageManager
            sm?.storageVolumes?.forEach { vol ->
                if (!vol.isPrimary) {
                    val dir = extractStorageVolumeDirectory(vol)
                    if (dir != null) {
                        val uuid = vol.uuid?.takeIf { it.isNotBlank() }
                        if (uuid != null) map[uuid] = dir
                        if (dir.name.isNotBlank()) map.putIfAbsent(dir.name, dir)
                    }
                }
            }
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to query StorageManager volumes", t)
        }

        // 2. Context.getExternalFilesDirs(null): works on all API levels without reflection.
        //    Example: /storage/1234-5678/Android/data/<pkg>/files -> /storage/1234-5678
        try {
            val primaryNorm = normalizePath(Environment.getExternalStorageDirectory())
            context.getExternalFilesDirs(null)?.filterNotNull()?.forEach { extDir ->
                val volRoot = extractVolumeRootFromAppExternalDir(extDir) ?: return@forEach
                val volNorm = normalizePath(volRoot)
                if (volNorm != primaryNorm && volRoot.name.isNotBlank()) {
                    map.putIfAbsent(volRoot.name, volRoot)
                }
            }
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to inspect external files dirs", t)
        }

        return map
    }

    @JvmStatic
    fun extractVolumeRootFromAppExternalDir(appExternalDir: File): File? {
        val path = appExternalDir.absolutePath.replace('\\', '/')
        val marker = "/Android/data/"
        val idx = path.indexOf(marker)
        if (idx <= 0) return null
        val rootPath = path.substring(0, idx)
        return rootPath.takeIf { it.startsWith("/") }?.let { File(it) }
    }

    private fun extractStorageVolumeDirectory(volume: StorageVolume): File? {
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                volume.directory?.let { return it }
            } catch (_: Throwable) {
            }
        }
        try {
            val method = volume.javaClass.getMethod("getPathFile")
            (method.invoke(volume) as? File)?.let { return it }
        } catch (_: Throwable) {
        }
        try {
            val method = volume.javaClass.getMethod("getPath")
            val path = method.invoke(volume) as? String
            if (!path.isNullOrBlank()) return File(path)
        } catch (_: Throwable) {
        }
        return null
    }

    /**
     * Lists currently mounted storage roots (primary internal storage plus any removable TF/SD
     * cards or USB volumes) for quick-pick hints in the manual path dialog.
     */
    @JvmStatic
    fun listMountedStorageRoots(context: Context): List<MountedStorageRoot> {
        val result = ArrayList<MountedStorageRoot>()
        val seen = HashSet<String>()

        val primary = Environment.getExternalStorageDirectory()
        val primaryNorm = normalizePath(primary)
        seen.add(primaryNorm)
        result.add(
            MountedStorageRoot(
                label = context.getString(R.string.linked_storage_internal),
                root = primary,
                isRemovable = false,
                uuid = null
            )
        )

        try {
            val sm = context.getSystemService(Context.STORAGE_SERVICE) as? StorageManager
            sm?.storageVolumes?.forEach { vol ->
                if (!vol.isPrimary) {
                    val state = vol.state
                    if (state != Environment.MEDIA_MOUNTED && state != Environment.MEDIA_MOUNTED_READ_ONLY) {
                        return@forEach
                    }
                    val dir = extractStorageVolumeDirectory(vol) ?: return@forEach
                    val norm = normalizePath(dir)
                    if (seen.add(norm)) {
                        val desc = runCatching { vol.getDescription(context) }.getOrNull()?.takeIf { it.isNotBlank() }
                        val uuid = vol.uuid?.takeIf { it.isNotBlank() } ?: dir.name
                        val label = desc ?: context.getString(R.string.linked_storage_sd_card, uuid)
                        result.add(MountedStorageRoot(label, dir, vol.isRemovable, uuid))
                    }
                }
            }
        } catch (_: Throwable) {
        }

        // Supplement with any removable volume discovered via getExternalFilesDirs(null).
        for ((uuid, dir) in discoverExternalVolumeRoots(context)) {
            val norm = normalizePath(dir)
            if (seen.add(norm) && dir.isDirectory) {
                result.add(
                    MountedStorageRoot(
                        label = context.getString(R.string.linked_storage_sd_card, uuid),
                        root = dir,
                        isRemovable = true,
                        uuid = uuid
                    )
                )
            }
        }

        return result
    }

    @JvmStatic
    fun resolveManualPath(rawInput: String): File? {
        var cleaned = rawInput.trim()
        if (cleaned.length >= 2 &&
            ((cleaned.startsWith("\"") && cleaned.endsWith("\"")) ||
                (cleaned.startsWith("'") && cleaned.endsWith("'")))
        ) {
            cleaned = cleaned.substring(1, cleaned.length - 1).trim()
        }
        if (cleaned.isEmpty() || cleaned.indexOf('\u0000') >= 0) return null
        val primaryRoot = Environment.getExternalStorageDirectory().absolutePath
            .trimEnd('/')
            .ifEmpty { "/storage/emulated/0" }
        if (cleaned.startsWith("sdcard/", ignoreCase = true) || cleaned.equals("sdcard", ignoreCase = true)) {
            cleaned = primaryRoot + cleaned.substring("sdcard".length)
        } else if (cleaned.startsWith("/sdcard/", ignoreCase = true) ||
            cleaned.equals("/sdcard", ignoreCase = true)
        ) {
            cleaned = primaryRoot + cleaned.substring("/sdcard".length)
        }
        if (!cleaned.startsWith("/")) return null
        return File(cleaned)
    }

    /**
     * Extracts or reads a cached icon for a linked / read-only game directory without ever writing
     * `.xsystem4.ico` into [gameDir].
     */
    @JvmStatic
    @JvmOverloads
    fun findOrExtractIconReadOnly(context: Context, gameDir: File, prelistedFiles: List<File>? = null): File? {
        val files = prelistedFiles ?: gameDir.listFiles()?.filter { it.isFile } ?: return null
        files.firstOrNull { it.isFile && it.extension.equals("ico", ignoreCase = true) }?.let { return it }

        val exeFiles = files.filter { file ->
            file.isFile && file.extension.equals("exe", ignoreCase = true) &&
                !file.name.equals("OpenSaveFolder.exe", ignoreCase = true) &&
                !file.name.equals("ResetConfig.exe", ignoreCase = true) &&
                !file.name.equals("Uninstaller.exe", ignoreCase = true)
        }
        if (exeFiles.isEmpty()) return null

        val cacheDir = File(context.applicationContext.cacheDir, ICON_CACHE_DIR)
        val pathHash = shortPathHash(normalizePath(gameDir))
        val cachedIcon = File(cacheDir, "$pathHash.ico")
        val noIconMarker = File(cacheDir, "$pathHash.noicon")
        val newestExeMtime = exeFiles.maxOf { it.lastModified() }
        if (cachedIcon.isFile && cachedIcon.length() > 0L && cachedIcon.lastModified() >= newestExeMtime) {
            return cachedIcon
        }
        if (noIconMarker.isFile && noIconMarker.lastModified() >= newestExeMtime) {
            return null
        }

        try {
            for (exeFile in exeFiles) {
                val bytes = PEResourceExtractor.create(exeFile)?.extractIcon() ?: continue
                if (!cacheDir.isDirectory && !cacheDir.mkdirs()) return null
                val tmp = File(cacheDir, "${cachedIcon.name}.${System.nanoTime()}.tmp")
                tmp.writeBytes(bytes)
                if (!tmp.renameTo(cachedIcon)) {
                    cachedIcon.writeBytes(bytes)
                    tmp.delete()
                }
                if (noIconMarker.exists()) {
                    noIconMarker.delete()
                }
                return cachedIcon
            }
            if (cacheDir.isDirectory || cacheDir.mkdirs()) {
                noIconMarker.writeBytes(ByteArray(0))
                noIconMarker.setLastModified(maxOf(System.currentTimeMillis(), newestExeMtime))
            }
        } catch (t: Throwable) {
            Log.e(TAG, "Failed to extract icon to cache for linked dir: $gameDir", t)
        }
        return null
    }

    /**
     * Verifies whether [dir] is actually writable on the underlying filesystem (not just POSIX
     * permission bits, which can misreport read-only FUSE/TF card mounts).
     * Call ONLY right before user-initiated mutations (e.g. MOD / patch installs), never during
     * passive scanning or game launch.
     */
    @JvmStatic
    fun isDirectoryWritable(dir: File): Boolean {
        if (!dir.isDirectory) return false
        val state = runCatching { Environment.getExternalStorageState(dir) }.getOrNull()
        if (state == Environment.MEDIA_MOUNTED_READ_ONLY) return false
        val probe = File(dir, ".alicehub_rw_probe_${System.nanoTime()}.tmp")
        return try {
            if (!probe.createNewFile()) return false
            true
        } catch (_: Throwable) {
            false
        } finally {
            try {
                if (probe.exists()) probe.delete()
            } catch (_: Throwable) {
            }
        }
    }
}
