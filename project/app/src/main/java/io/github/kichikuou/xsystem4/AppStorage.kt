package io.github.kichikuou.xsystem4

import android.Manifest
import android.content.ContentResolver
import android.content.Context
import android.content.SharedPreferences
import android.content.pm.PackageManager
import android.media.MediaScannerConnection
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.DocumentsContract
import android.util.Log
import java.io.DataInputStream
import java.io.File
import java.io.FileNotFoundException
import java.io.IOException
import java.io.OutputStream
import java.nio.file.FileAlreadyExistsException
import java.nio.file.Files
import java.nio.file.LinkOption
import java.nio.file.Path
import java.nio.file.StandardCopyOption
import java.nio.file.StandardOpenOption
import java.security.MessageDigest
import java.util.Base64
import java.util.Locale
import java.util.UUID

object AppStorage {
    const val NOMEDIA = ".nomedia"
    private const val GAMES = "games"
    private const val SAVES = "saves"
    private const val SAVE_BACKUPS = "save_backups"
    private const val XSYSTEM4_HOME = ".xsystem4"
    private const val PATH_PREFS = "public_storage_paths"
    private const val NOMEDIA_PREFS = "alicehub_nomedia"
    private const val NOMEDIA_BACKFILL_VERSION = 2
    private const val NOMEDIA_BACKFILL_ROOTS_KEY = "backfill_v${NOMEDIA_BACKFILL_VERSION}_roots"
    private const val MAX_NOMEDIA_WALK_DEPTH = 32
    private const val MEDIA_SCAN_BATCH_SIZE = 64
    private const val MIGRATION_ROOT_KEY = "attempted_root"
    private const val MIGRATION_LAYOUT_KEY = "attempted_layout"
    private const val MIGRATION_INCOMPLETE_KEY = "migration_incomplete"
    private const val MIGRATION_RETAINED_KEY = "retained_saves"
    private const val MIGRATION_ATTEMPTED_STAGING_KEY = "attempted_staging"
    private const val MIGRATION_NOTICE_KEY = "migration_notice_shown"
    private const val MIGRATION_STAGING_KEY = "active_staging"
    private const val MIGRATION_STAGING_PREFIX = ".alicehub-migration-"
    private val publicDirectories = listOf(GAMES, SAVES, SAVE_BACKUPS)
    private val noMediaBackfillLock = Any()

    private enum class NoMediaMarkerStatus {
        CREATED,
        EXISTING_TOUCHED,
        EXISTING_UNCHANGED,
        FAILED
    }

    private data class NoMediaWalkResult(
        val anyCreated: Boolean,
        val hadFailures: Boolean
    )

    @Volatile
    internal var mediaScanInvoker: (Context, Array<String>) -> Unit = { ctx, paths ->
        MediaScannerConnection.scanFile(ctx.applicationContext ?: ctx, paths, null, null)
    }

    internal fun resetMediaScanInvokerForTest() {
        mediaScanInvoker = { ctx, paths ->
            MediaScannerConnection.scanFile(ctx.applicationContext ?: ctx, paths, null, null)
        }
    }

    fun hasPermission(context: Context): Boolean =
        if (Build.VERSION.SDK_INT >= 30) Environment.isExternalStorageManager(Environment.getExternalStorageDirectory())
        else context.checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED

    fun publicRoot(context: Context): File? {
        if (!AppSettings.prefersPublicStorage(context) || !hasPermission(context)) return null
        val shared = sharedStorageDirectory(context)
        return shared.takeIf { isSharedStorageMounted(shared) }
    }

    internal fun resolveCanonicalOrNormalizedPath(file: File): Path {
        val normalized = file.toPath().toAbsolutePath().normalize()
        val suffix = ArrayList<String>()
        var cursor: Path? = normalized
        while (cursor != null && !Files.exists(cursor)) {
            val name = cursor.fileName?.toString() ?: break
            suffix.add(name)
            cursor = cursor.parent
        }
        var base = if (cursor != null) {
            runCatching { cursor.toRealPath() }.getOrElse { cursor }
        } else {
            normalized
        }
        for (i in suffix.indices.reversed()) {
            base = base.resolve(suffix[i])
        }
        return base.normalize()
    }

    internal fun isSharedStorageMounted(root: File): Boolean {
        val state = runCatching { Environment.getExternalStorageState(root) }.getOrNull()
        if (state == Environment.MEDIA_MOUNTED) return true
        if (state != null && state != Environment.MEDIA_UNKNOWN) return false
        // Some providers/older test harnesses cannot resolve the state of a subdirectory under
        // primary storage. Only fall back to primary volume state when root is under primary
        // external storage, never for an ejected removable SD card / USB volume.
        val rootPath = resolveCanonicalOrNormalizedPath(root)
        val primaryPath = resolveCanonicalOrNormalizedPath(Environment.getExternalStorageDirectory())
        val underPrimary = rootPath == primaryPath || rootPath.startsWith(primaryPath)
        return underPrimary && Environment.getExternalStorageState() == Environment.MEDIA_MOUNTED
    }

    fun defaultSharedStorageDirectory(): File =
        File(Environment.getExternalStorageDirectory(), "AliceHub")

    /** The configured public root, or the default AliceHub directory when no override is set. */
    fun sharedStorageDirectory(context: Context): File =
        AppSettings.getPublicStorageDirectory(context)?.let(::File) ?: defaultSharedStorageDirectory()

    fun sharedStoragePath(context: Context): String = sharedStorageDirectory(context).absolutePath

    fun isUsingDefaultSharedStorageDirectory(context: Context): Boolean =
        resolveCanonicalOrNormalizedPath(sharedStorageDirectory(context)) ==
            resolveCanonicalOrNormalizedPath(defaultSharedStorageDirectory())

    fun privateGamesPath(context: Context): String {
        val external = mountedLegacyGameRoots(context).firstOrNull {
            Environment.getExternalStorageState(it) == Environment.MEDIA_MOUNTED
        }
        return (external ?: File(context.filesDir, GAMES)).absolutePath
    }

    fun privateSavesPath(context: Context): String = File(context.filesDir, SAVES).absolutePath

    fun activeDisplayPath(context: Context): String =
        publicRoot(context)?.absolutePath ?: privateGamesPath(context)

    fun isSharedSaveDocument(context: Context, uri: Uri, tree: Boolean = false): Boolean {
        val resolved = if (uri.scheme.equals("file", ignoreCase = true)) {
            uri.path?.takeIf { it.isNotBlank() }?.let(::File)
        } else {
            val authority = uri.authority ?: return false
            val documentId = try {
                if (tree) DocumentsContract.getTreeDocumentId(uri) else DocumentsContract.getDocumentId(uri)
            } catch (_: Throwable) {
                null
            } ?: return false
            LinkedGameStorage.resolveDocumentIdToFile(context, authority, documentId)
        } ?: return false
        val destination = resolveCanonicalOrNormalizedPath(resolved).toString().lowercase(Locale.ROOT)
        val saves = resolveCanonicalOrNormalizedPath(File(sharedStorageDirectory(context), SAVES))
            .toString().lowercase(Locale.ROOT)
        return destination == saves || destination.startsWith(saves + File.separator)
    }

    /**
     * Opens a SAF output stream with `"wt"` so overwriting an existing document truncates
     * trailing bytes on Android 10+, falling back to default `"w"` only when a custom provider
     * rejects `"wt"`.
     */
    @Throws(FileNotFoundException::class)
    fun openTruncatingOutputStream(resolver: ContentResolver, uri: Uri): OutputStream? {
        return try {
            resolver.openOutputStream(uri, "wt")
        } catch (_: IllegalArgumentException) {
            resolver.openOutputStream(uri)
        } catch (_: FileNotFoundException) {
            resolver.openOutputStream(uri)
        } catch (_: UnsupportedOperationException) {
            resolver.openOutputStream(uri)
        }
    }

    private fun mountedLegacyGameRoots(context: Context): List<File> =
        context.getExternalFilesDirs(null).filterNotNull().filter {
            val state = Environment.getExternalStorageState(it)
            state == Environment.MEDIA_MOUNTED || state == Environment.MEDIA_MOUNTED_READ_ONLY
        }

    fun gameRoots(context: Context): List<File> {
        val legacy = mountedLegacyGameRoots(context)
        val internal = File(context.filesDir, GAMES)
        val shared = publicGamesRoot(context)
        val first = shared ?: legacy.firstOrNull {
            Environment.getExternalStorageState(it) == Environment.MEDIA_MOUNTED
        } ?: internal.apply { mkdirs() }
        return (listOf(first) + legacy + listOfNotNull(internal.takeIf { it.isDirectory })).distinct()
    }

    fun publicGamesRoot(context: Context): File? =
        publicRoot(context)?.let { File(it, GAMES) }?.takeIf { it.isDirectory }

    fun gameScanRoots(context: Context, roots: List<File> = gameRoots(context)): List<File> {
        val shared = publicGamesRoot(context) ?: return roots
        return roots.sortedBy { it == shared }
    }

    fun privateGameNamesForInstall(context: Context, destination: File): Set<String> {
        val reserved = LinkedGameStorage.reservedSaveDirKeys(context).toMutableSet()
        if (destination.canonicalFile != publicGamesRoot(context)?.canonicalFile) return reserved
        gameRoots(context).filter { it.canonicalFile != destination.canonicalFile }
            .flatMap { it.list().orEmpty().asList() }
            .filterNot { it.startsWith(".") }
            .mapTo(reserved) { gameDirectoryKey(it) }
        return reserved
    }

    @JvmOverloads
    fun noMediaScanPath(directory: File, sdkInt: Int = Build.VERSION.SDK_INT): String =
        if (sdkInt >= Build.VERSION_CODES.Q) directory.absolutePath else File(directory, NOMEDIA).absolutePath

    private fun triggerMediaScan(context: Context, directories: Collection<File>) {
        if (directories.isEmpty()) return
        val appCtx = context.applicationContext ?: context
        val scanPaths = LinkedHashSet<String>(directories.size)
        for (dir in directories) {
            scanPaths.add(noMediaScanPath(dir))
        }
        if (scanPaths.isEmpty()) return
        val pathList = ArrayList(scanPaths)
        var offset = 0
        while (offset < pathList.size) {
            val end = minOf(offset + MEDIA_SCAN_BATCH_SIZE, pathList.size)
            val batch = pathList.subList(offset, end).toTypedArray()
            try {
                mediaScanInvoker(appCtx, batch)
            } catch (_: Throwable) {
            }
            offset = end
        }
    }

    private fun isRealDirectory(file: File): Boolean {
        val path = file.toPath()
        return !Files.isSymbolicLink(path) && Files.isDirectory(path, LinkOption.NOFOLLOW_LINKS)
    }

    private fun isNoMediaRegularFile(file: File): Boolean =
        file.name == NOMEDIA && Files.isRegularFile(file.toPath(), LinkOption.NOFOLLOW_LINKS)

    private fun ensureNoMediaMarkerOnly(directory: File, touchExisting: Boolean): NoMediaMarkerStatus {
        if (!isRealDirectory(directory)) return NoMediaMarkerStatus.FAILED
        val nomedia = File(directory, NOMEDIA)
        val nomediaPath = nomedia.toPath()
        if (Files.exists(nomediaPath, LinkOption.NOFOLLOW_LINKS)) {
            if (touchExisting && Files.isRegularFile(nomediaPath, LinkOption.NOFOLLOW_LINKS)) {
                runCatching { nomedia.setLastModified(System.currentTimeMillis()) }
                return NoMediaMarkerStatus.EXISTING_TOUCHED
            }
            return NoMediaMarkerStatus.EXISTING_UNCHANGED
        }
        return try {
            Files.createFile(nomediaPath)
            NoMediaMarkerStatus.CREATED
        } catch (_: FileAlreadyExistsException) {
            NoMediaMarkerStatus.EXISTING_UNCHANGED
        } catch (e: IOException) {
            Log.w("AppStorage", "Could not create $nomedia", e)
            NoMediaMarkerStatus.FAILED
        } catch (e: SecurityException) {
            Log.w("AppStorage", "Could not create $nomedia", e)
            NoMediaMarkerStatus.FAILED
        }
    }

    private fun activeManagedRootCanonicalPaths(context: Context): List<String> {
        val roots = ArrayList<String>(4)
        publicGamesRoot(context)?.let { root ->
            runCatching { root.canonicalPath }.getOrNull()?.let { roots.add(it) }
        }
        for (legacy in mountedLegacyGameRoots(context)) {
            runCatching { legacy.canonicalPath }.getOrNull()?.let { roots.add(it) }
        }
        runCatching { File(context.filesDir, GAMES).canonicalPath }.getOrNull()?.let { roots.add(it) }
        return roots
    }

    private fun collectNoMediaExclusions(context: Context): Pair<List<String>, Set<String>> {
        val excludedPrefixes = ArrayList<String>(8)
        val exactExcluded = HashSet<String>(4)
        runCatching { context.filesDir.canonicalPath }.getOrNull()?.let { excludedPrefixes.add(it) }
        runCatching { Environment.getExternalStorageDirectory().canonicalPath }.getOrNull()?.let { exactExcluded.add(it) }
        // Derive Pictures path from getExternalFilesDirs(null) instead of calling
        // getExternalFilesDirs(DIRECTORY_PICTURES), which creates an empty Pictures/ folder on disk.
        context.getExternalFilesDirs(null)?.filterNotNull()?.forEach { root ->
            runCatching { root.canonicalPath }.getOrNull()?.let { exactExcluded.add(it) }
            runCatching { File(root, Environment.DIRECTORY_PICTURES).canonicalPath }
                .getOrNull()?.let { excludedPrefixes.add(it) }
        }
        // Preserve LinkedGameStorage's safety invariant: never write/touch .nomedia inside
        // user-owned linked game or linked library subtrees (including links pointing into an
        // inactive shared AliceHub/ directory when prefersPublicStorage is false).
        val activeManagedRoots = activeManagedRootCanonicalPaths(context)
        fun isInsideActiveManaged(path: String): Boolean = activeManagedRoots.any { root ->
            path == root || path.startsWith(root + File.separator)
        }
        for (entry in LinkedGameStorage.getEntries(context)) {
            val entryFile = File(entry.path)
            val canonical = runCatching { entryFile.canonicalPath }.getOrNull()
                ?: LinkedGameStorage.normalizePathString(entry.path)
            if (canonical.isNotEmpty() && !isInsideActiveManaged(canonical)) {
                excludedPrefixes.add(canonical)
            }
            if (entry.type == LinkedEntryType.LIBRARY && entryFile.isDirectory) {
                entryFile.listFiles()?.forEach { child ->
                    if (!child.name.startsWith(".") && child.isDirectory) {
                        val childCanonical = runCatching { child.canonicalPath }.getOrNull()
                        if (!childCanonical.isNullOrEmpty() && !isInsideActiveManaged(childCanonical)) {
                            excludedPrefixes.add(childCanonical)
                        }
                    }
                }
            }
        }
        return excludedPrefixes to exactExcluded
    }

    private fun isNoMediaPathExcluded(
        canonicalPath: String,
        excludedPrefixes: List<String>,
        exactExcluded: Set<String>
    ): Boolean {
        if (canonicalPath in exactExcluded) return true
        return excludedPrefixes.any { root ->
            canonicalPath == root || canonicalPath.startsWith(root + File.separator)
        }
    }

    private fun isTransientSkipDirForNoMediaWalk(name: String): Boolean =
        name == NOMEDIA ||
            name.startsWith(MIGRATION_STAGING_PREFIX) ||
            name.startsWith(".migrated-") ||
            name.startsWith(".trash_") ||
            name.startsWith(".restore_staging_") ||
            name.startsWith(".restore_old_") ||
            name.startsWith(".reinstall_backup_") ||
            name == ".online_mod_cache" ||
            name == UncensoredPatchManager.CACHE_DIR_NAME

    private fun existingWritableSharedRoot(context: Context): File? {
        if (!hasPermission(context)) return null
        val shared = sharedStorageDirectory(context)
        if (!isRealDirectory(shared)) return null
        if (!isSharedStorageMounted(shared) || !shared.canWrite()) return null
        return shared
    }

    private fun ensureNoMediaTreeInternal(
        rootDir: File,
        excludedPrefixes: List<String>,
        exactExcluded: Set<String>,
        touchExisting: Boolean,
        rescanExisting: Boolean,
        dirsToScan: MutableCollection<File>?
    ): NoMediaWalkResult {
        if (!isRealDirectory(rootDir)) return NoMediaWalkResult(anyCreated = false, hadFailures = true)
        val rootCanonical = runCatching { rootDir.canonicalPath }.getOrNull()
            ?: return NoMediaWalkResult(anyCreated = false, hadFailures = true)
        if (isNoMediaPathExcluded(rootCanonical, excludedPrefixes, exactExcluded)) {
            return NoMediaWalkResult(anyCreated = false, hadFailures = false)
        }
        val rootPrefix = rootCanonical + File.separator
        val visited = HashSet<String>()
        val queue = ArrayDeque<Pair<File, Int>>()
        queue.add(rootDir to 0)
        var anyCreated = false
        var hadFailures = false
        while (queue.isNotEmpty()) {
            val (dir, depth) = queue.removeFirst()
            if (!isRealDirectory(dir)) continue
            val canonical = runCatching { dir.canonicalPath }.getOrNull() ?: continue
            if (canonical != rootCanonical && !canonical.startsWith(rootPrefix)) continue
            if (isNoMediaPathExcluded(canonical, excludedPrefixes, exactExcluded)) continue
            if (!visited.add(canonical)) continue
            when (ensureNoMediaMarkerOnly(dir, touchExisting)) {
                NoMediaMarkerStatus.CREATED -> {
                    anyCreated = true
                    dirsToScan?.add(dir)
                }
                NoMediaMarkerStatus.EXISTING_TOUCHED -> {
                    dirsToScan?.add(dir)
                }
                NoMediaMarkerStatus.EXISTING_UNCHANGED -> {
                    if (rescanExisting && isNoMediaRegularFile(File(dir, NOMEDIA))) {
                        dirsToScan?.add(dir)
                    }
                }
                NoMediaMarkerStatus.FAILED -> {
                    hadFailures = true
                }
            }
            if (depth >= MAX_NOMEDIA_WALK_DEPTH) continue
            val children = dir.listFiles()
            if (children == null) {
                hadFailures = true
                continue
            }
            for (child in children) {
                if (isTransientSkipDirForNoMediaWalk(child.name)) continue
                if (!isRealDirectory(child)) continue
                queue.add(child to (depth + 1))
            }
        }
        return NoMediaWalkResult(anyCreated = anyCreated, hadFailures = hadFailures)
    }

    internal fun isDetectedGameDirectory(dir: File, prelistedChildren: Array<out File>? = null): Boolean {
        if (!isRealDirectory(dir)) return false
        val children = prelistedChildren ?: dir.listFiles() ?: return false
        val files = children.filter { it.isFile }
        val fileNames = files.map { it.name }
        if (GameCatalog.isSystem3xGameFiles(fileNames)) return true
        val ini = resolveLaunchIniFile(dir, files)
        return files.any { it.name == ini.name } || ini.exists()
    }

    /**
     * Ensures a `.nomedia` marker exists inside [directory] so Android MediaStore / Gallery
     * skips indexing game resources under this directory. Returns `true` if a new `.nomedia`
     * file was created.
     */
    @JvmOverloads
    fun ensureNoMedia(directory: File, context: Context? = null): Boolean {
        val created = ensureNoMediaMarkerOnly(directory, touchExisting = false) == NoMediaMarkerStatus.CREATED
        if (created && context != null) {
            triggerMediaScan(context, listOf(directory))
        }
        return created
    }

    /**
     * Ensures `.nomedia` markers exist in [dir] and every newly created ancestor directory
     * strictly below [stopAtExclusive] (non-scanning, symlink-safe). Used during in-progress
     * copy/extraction into pre-marked staging trees so MediaStore's FileObserver never indexes
     * newly written subdirectories.
     */
    internal fun ensureNoMediaAncestors(dir: File, stopAtExclusive: File) {
        val stopCanonical = runCatching { stopAtExclusive.canonicalPath }.getOrNull() ?: return
        val stopPrefix = stopCanonical + File.separator
        var cur: File? = dir
        var depth = 0
        while (cur != null && depth <= MAX_NOMEDIA_WALK_DEPTH) {
            val current = cur
            if (!isRealDirectory(current)) break
            val curCanonical = runCatching { current.canonicalPath }.getOrNull() ?: break
            if (curCanonical == stopCanonical || !curCanonical.startsWith(stopPrefix)) break
            ensureNoMediaMarkerOnly(current, touchExisting = false)
            cur = current.parentFile
            depth++
        }
    }

    /**
     * Ensures `.nomedia` markers exist on a temporary staging directory before writing or
     * extracting game assets so MediaStore's inotify FileObserver ignores files as they are
     * written. Respects internal storage, Pictures/, external root, symlink, and read-only
     * exclusions, and intentionally skips MediaStore scanning until finalization.
     */
    @JvmOverloads
    internal fun ensureNoMediaForStagingDirectory(
        context: Context,
        stagingDir: File,
        recursive: Boolean = false
    ): Boolean {
        if (!isRealDirectory(stagingDir)) return false
        val state = runCatching { Environment.getExternalStorageState(stagingDir) }.getOrNull()
        if (state == Environment.MEDIA_MOUNTED_READ_ONLY) return false
        val (excludedPrefixes, exactExcluded) = collectNoMediaExclusions(context)
        if (recursive) {
            return ensureNoMediaTreeInternal(
                rootDir = stagingDir,
                excludedPrefixes = excludedPrefixes,
                exactExcluded = exactExcluded,
                touchExisting = false,
                rescanExisting = false,
                dirsToScan = null
            ).anyCreated
        }
        val canonical = runCatching { stagingDir.canonicalPath }.getOrNull() ?: return false
        if (isNoMediaPathExcluded(canonical, excludedPrefixes, exactExcluded)) return false
        return ensureNoMediaMarkerOnly(stagingDir, touchExisting = false) == NoMediaMarkerStatus.CREATED
    }

    /**
     * Ensures `.nomedia` markers exist in shared public storage (`AliceHub/`) and its top-level
     * managed subdirectories (`games/`, `saves/`, `save_backups/`, `.xsystem4/`, `games/.xsystem4/`)
     * whenever storage permission is granted and `AliceHub/` exists on mounted writable storage
     * (even if [AppSettings.prefersPublicStorage] is currently false, so older shared directories
     * remain hidden without ever creating an absent `AliceHub/` folder).
     */
    fun ensureNoMediaForPublicStorage(context: Context) {
        val shared = existingWritableSharedRoot(context) ?: return
        val (excludedPrefixes, exactExcluded) = collectNoMediaExclusions(context)
        val targets = ArrayList<File>(6)
        if (isUsingDefaultSharedStorageDirectory(context)) {
            targets.add(shared)
        }
        targets.add(File(shared, GAMES))
        targets.add(File(shared, SAVES))
        targets.add(File(shared, SAVE_BACKUPS))
        targets.add(File(shared, XSYSTEM4_HOME))
        targets.add(File(File(shared, GAMES), XSYSTEM4_HOME))
        val createdDirs = ArrayList<File>(targets.size)
        for (dir in targets) {
            if (!isRealDirectory(dir) || !dir.canWrite()) continue
            val canonical = runCatching { dir.canonicalPath }.getOrNull() ?: continue
            if (isNoMediaPathExcluded(canonical, excludedPrefixes, exactExcluded)) continue
            if (ensureNoMediaMarkerOnly(dir, touchExisting = false) == NoMediaMarkerStatus.CREATED) {
                createdDirs.add(dir)
            }
        }
        if (createdDirs.isNotEmpty()) {
            triggerMediaScan(context, createdDirs)
        }
    }

    /**
     * Ensures `.nomedia` markers exist inside an installed game directory (and by default all of
     * its nested subdirectories) on external/shared storage. Skips internal app-private storage
     * under [Context.getFilesDir] (not scanned by MediaStore), app-external root directories,
     * `Pictures` screenshot directories, symlinks, and read-only volumes.
     *
     * Returns `true` if at least one new `.nomedia` marker was created.
     */
    @JvmOverloads
    fun ensureNoMediaForGameDirectory(
        context: Context,
        gameDir: File,
        recursive: Boolean = true,
        rescanExisting: Boolean = false
    ): Boolean {
        if (!isRealDirectory(gameDir)) return false
        val state = runCatching { Environment.getExternalStorageState(gameDir) }.getOrNull()
        if (state == Environment.MEDIA_MOUNTED_READ_ONLY) return false
        val (excludedPrefixes, exactExcluded) = collectNoMediaExclusions(context)
        val dirsToScan = LinkedHashSet<File>()
        val anyCreated = if (recursive) {
            ensureNoMediaTreeInternal(
                rootDir = gameDir,
                excludedPrefixes = excludedPrefixes,
                exactExcluded = exactExcluded,
                touchExisting = false,
                rescanExisting = rescanExisting,
                dirsToScan = dirsToScan
            ).anyCreated
        } else {
            val gamePath = runCatching { gameDir.canonicalPath }.getOrNull() ?: return false
            if (isNoMediaPathExcluded(gamePath, excludedPrefixes, exactExcluded)) return false
            when (ensureNoMediaMarkerOnly(gameDir, touchExisting = false)) {
                NoMediaMarkerStatus.CREATED -> {
                    dirsToScan.add(gameDir)
                    true
                }
                NoMediaMarkerStatus.EXISTING_UNCHANGED -> {
                    if (rescanExisting && isNoMediaRegularFile(File(gameDir, NOMEDIA))) {
                        dirsToScan.add(gameDir)
                    }
                    false
                }
                else -> false
            }
        }
        if (dirsToScan.isNotEmpty()) {
            triggerMediaScan(context, dirsToScan)
        }
        return anyCreated
    }

    /**
     * Runs a versioned one-time `.nomedia` backfill for each currently accessible managed storage
     * root that has not yet been backfilled at [NOMEDIA_BACKFILL_VERSION]:
     * - Existing shared public `AliceHub/` (when storage permission is granted and `AliceHub/`
     *   exists writable on disk, regardless of [AppSettings.prefersPublicStorage]), walking ALL
     *   nested directories (`games/`, `saves/`, `save_backups/`, `.xsystem4/`, and all subdirs).
     * - Mounted writable app-external roots (`getExternalFilesDirs(null)`), walking every detected
     *   game directory (and all nested subdirectories) plus `.xsystem4/`, while strictly skipping
     *   the root itself, `Pictures/`, arbitrary non-game directories, and symlinks.
     *
     * Existing regular `.nomedia` files are touched (`setLastModified`) and all marked directories
     * are submitted in batches to [MediaScannerConnection.scanFile] so Android MediaStore and OEM
     * Galleries evict previously indexed media buckets without deleting any user files.
     *
     * Per-root completion is persisted so subsequent runs are O(1) no-ops, while newly accessible
     * roots (e.g., granting storage permission later or creating `AliceHub/`) are automatically
     * backfilled on the next check. Returns `true` if backfill executed for at least one root.
     */
    private fun isRootBackfilled(context: Context, root: File): Boolean {
        val canonical = runCatching { root.canonicalPath }.getOrNull() ?: return false
        val appCtx = context.applicationContext ?: context
        val prefs = appCtx.getSharedPreferences(NOMEDIA_PREFS, Context.MODE_PRIVATE)
        return canonical in prefs.getStringSet(NOMEDIA_BACKFILL_ROOTS_KEY, emptySet()).orEmpty()
    }

    private fun walkSharedNoMedia(
        context: Context,
        sharedRoot: File,
        excludedPrefixes: List<String>,
        exactExcluded: Set<String>,
        touchExisting: Boolean,
        rescanExisting: Boolean,
        dirsToScan: MutableCollection<File>?
    ): Boolean {
        if (isUsingDefaultSharedStorageDirectory(context)) {
            return ensureNoMediaTreeInternal(
                rootDir = sharedRoot,
                excludedPrefixes = excludedPrefixes,
                exactExcluded = exactExcluded,
                touchExisting = touchExisting,
                rescanExisting = rescanExisting,
                dirsToScan = dirsToScan
            ).hadFailures
        }
        // For a custom public storage directory, only walk AliceHub's managed subdirectories so
        // unrelated sibling user folders (e.g. Photos/Music) are never marked with .nomedia.
        val managedDirs = listOf(
            File(sharedRoot, GAMES),
            File(sharedRoot, SAVES),
            File(sharedRoot, SAVE_BACKUPS),
            File(sharedRoot, XSYSTEM4_HOME)
        )
        var hadFailures = false
        for (dir in managedDirs) {
            if (!isRealDirectory(dir)) continue
            val walk = ensureNoMediaTreeInternal(
                rootDir = dir,
                excludedPrefixes = excludedPrefixes,
                exactExcluded = exactExcluded,
                touchExisting = touchExisting,
                rescanExisting = rescanExisting,
                dirsToScan = dirsToScan
            )
            if (walk.hadFailures) hadFailures = true
        }
        return hadFailures
    }

    @JvmOverloads
    fun backfillNoMediaIfNeeded(context: Context, force: Boolean = false): Boolean = synchronized(noMediaBackfillLock) {
        val appCtx = context.applicationContext ?: context
        val prefs = appCtx.getSharedPreferences(NOMEDIA_PREFS, Context.MODE_PRIVATE)
        val completedRoots = prefs.getStringSet(NOMEDIA_BACKFILL_ROOTS_KEY, emptySet()).orEmpty()

        val sharedRoot = existingWritableSharedRoot(appCtx)
        val sharedCanonical = sharedRoot?.let { runCatching { it.canonicalPath }.getOrNull() }
        val needShared = sharedRoot != null && sharedCanonical != null && (force || sharedCanonical !in completedRoots)

        val pendingLegacyRoots = ArrayList<Pair<File, String>>()
        for (extRoot in mountedLegacyGameRoots(appCtx)) {
            if (!isRealDirectory(extRoot)) continue
            val state = runCatching { Environment.getExternalStorageState(extRoot) }.getOrNull()
            if (state != Environment.MEDIA_MOUNTED || !extRoot.canWrite()) continue
            val extCanonical = runCatching { extRoot.canonicalPath }.getOrNull() ?: continue
            if (force || extCanonical !in completedRoots) {
                pendingLegacyRoots.add(extRoot to extCanonical)
            }
        }

        if (!needShared && pendingLegacyRoots.isEmpty()) {
            return@synchronized false
        }

        val (excludedPrefixes, exactExcluded) = collectNoMediaExclusions(appCtx)
        val dirsToScan = LinkedHashSet<File>()
        val newlyCompleted = LinkedHashSet<String>()

        if (needShared && sharedRoot != null && sharedCanonical != null) {
            if (sharedRoot.listFiles() != null) {
                val hadFailures = walkSharedNoMedia(
                    context = appCtx,
                    sharedRoot = sharedRoot,
                    excludedPrefixes = excludedPrefixes,
                    exactExcluded = exactExcluded,
                    touchExisting = true,
                    rescanExisting = true,
                    dirsToScan = dirsToScan
                )
                if (!hadFailures) {
                    newlyCompleted.add(sharedCanonical)
                }
            }
        }

        for ((extRoot, extCanonical) in pendingLegacyRoots) {
            val children = extRoot.listFiles() ?: continue
            var rootHadFailures = false
            for (child in children) {
                if (!isRealDirectory(child) || isTransientSkipDirForNoMediaWalk(child.name)) continue
                val childCanonical = runCatching { child.canonicalPath }.getOrNull() ?: continue
                if (isNoMediaPathExcluded(childCanonical, excludedPrefixes, exactExcluded)) continue
                val isManaged = child.name == XSYSTEM4_HOME ||
                    (!child.name.startsWith(".") && isDetectedGameDirectory(child))
                if (!isManaged) continue
                val walk = ensureNoMediaTreeInternal(
                    rootDir = child,
                    excludedPrefixes = excludedPrefixes,
                    exactExcluded = exactExcluded,
                    touchExisting = true,
                    rescanExisting = true,
                    dirsToScan = dirsToScan
                )
                if (walk.hadFailures) {
                    rootHadFailures = true
                }
            }
            if (!rootHadFailures) {
                newlyCompleted.add(extCanonical)
            }
        }

        if (dirsToScan.isNotEmpty()) {
            triggerMediaScan(appCtx, dirsToScan)
        }

        if (newlyCompleted.isNotEmpty()) {
            val updated = HashSet<String>(completedRoots.size + newlyCompleted.size)
            updated.addAll(completedRoots)
            updated.addAll(newlyCompleted)
            prefs.edit().putStringSet(NOMEDIA_BACKFILL_ROOTS_KEY, updated).commit()
            true
        } else {
            false
        }
    }

    fun gameDirectoryKey(name: String): String = name.lowercase(Locale.ROOT)

    fun savesRoot(context: Context): File = dataRoot(context, SAVES)

    fun saveRoots(context: Context): List<File> =
        listOf(File(context.filesDir, SAVES), savesRoot(context)).distinct()

    fun saveDir(context: Context, name: String): File = File(dataHome(context, SAVES, name), "$SAVES/$name")

    fun backupDir(context: Context, name: String): File {
        val safeName = File(name).name
        return File(dataHome(context, SAVE_BACKUPS, safeName), "$SAVE_BACKUPS/$safeName")
    }

    private fun dataRoot(context: Context, name: String): File =
        publicRoot(context)?.let { File(it, name) }?.takeIf { it.isDirectory } ?: File(context.filesDir, name)

    private fun dataHome(context: Context, root: String, name: String): File {
        val legacy = File(context.filesDir, "$root/$name")
        val shared = dataRoot(context, root)
        if (shared == legacy.parentFile || (legacy.exists() && !isEmptyDirectory(legacy))) return context.filesDir
        val sharedDir = File(shared, name)
        if (exists(sharedDir) && !sharedDir.isDirectory) return context.filesDir
        return shared.parentFile ?: context.filesDir
    }

    fun resolveGamePath(context: Context, path: String): String {
        if (File(path).exists()) return path
        val moved = context.getSharedPreferences(PATH_PREFS, Context.MODE_PRIVATE).getString(path, null)
        val target = moved?.let(::File) ?: return path
        if (target.parentFile !in gameRoots(context)) return path
        return target.takeIf { it.isDirectory }?.absolutePath ?: path
    }

    @JvmOverloads
    fun resolveSavePath(context: Context, path: String, forLaunch: Boolean = false): String {
        val inputFile = File(path)
        if (!inputFile.isAbsolute) return path
        val candidate = resolveCanonicalOrNormalizedPath(inputFile)
        val privateSaves = resolveCanonicalOrNormalizedPath(File(context.filesDir, SAVES))
        val sharedSaves = resolveCanonicalOrNormalizedPath(File(sharedStorageDirectory(context), SAVES))
        val from = when {
            candidate != privateSaves && candidate.startsWith(privateSaves) -> privateSaves
            forLaunch && candidate != sharedSaves && candidate.startsWith(sharedSaves) -> sharedSaves
            else -> return path
        }
        val suffix = from.relativize(candidate)
        val saveName = suffix.getName(0).toString()
        val resolved = saveDir(context, saveName).toPath()
        return if (suffix.nameCount == 1) resolved.toString()
        else resolved.resolve(suffix.subpath(1, suffix.nameCount)).toString()
    }

    private data class CleanPreparationCache(
        val rootPath: String,
        val layout: String,
        val privateSavesMtime: Long,
        val privateBackupsMtime: Long,
        val privateSavesCount: Int,
        val privateBackupsCount: Int,
        val hasRetainedConflicts: Boolean
    )

    @Volatile
    private var cleanPreparationCache: CleanPreparationCache? = null

    fun invalidateStoragePreparationCache() {
        cleanPreparationCache = null
    }

    /**
     * Cheap in-memory prefs check (no filesystem walks/hashing) indicating whether the current
     * public storage root has already been prepared at least once.
     */
    internal fun isPublicRootPreparedInPrefs(context: Context, root: File): Boolean {
        val paths = context.getSharedPreferences(PATH_PREFS, Context.MODE_PRIVATE)
        val preparedRoot = paths.getString(MIGRATION_ROOT_KEY, null) ?: paths.getString("completed_root", null)
        return preparedRoot == root.absolutePath &&
            paths.getString(MIGRATION_STAGING_KEY, null) == paths.getString(MIGRATION_ATTEMPTED_STAGING_KEY, null)
    }

    /**
     * Background-safe check for [LauncherActivity.onResume]: caches clean status per storage root
     * and private directory state so repeated resumes avoid redundant recursive hashing.
     */
    internal fun checkPublicStoragePreparationCached(context: Context): Boolean {
        val root = publicRoot(context) ?: run {
            cleanPreparationCache = null
            return false
        }
        val savesDir = File(context.filesDir, SAVES)
        val backupsDir = File(context.filesDir, SAVE_BACKUPS)
        val savesMtime = if (savesDir.isDirectory) savesDir.lastModified() else -1L
        val backupsMtime = if (backupsDir.isDirectory) backupsDir.lastModified() else -1L
        val savesCount = if (savesDir.isDirectory) savesDir.list()?.size ?: -1 else 0
        val backupsCount = if (backupsDir.isDirectory) backupsDir.list()?.size ?: -1 else 0
        val layout = publicLayout(root)
        val cached = cleanPreparationCache
        if (cached != null &&
            !cached.hasRetainedConflicts &&
            cached.rootPath == root.absolutePath &&
            cached.layout == layout &&
            cached.privateSavesMtime == savesMtime &&
            cached.privateBackupsMtime == backupsMtime &&
            cached.privateSavesCount == savesCount &&
            cached.privateBackupsCount == backupsCount
        ) {
            return false
        }
        val needed = needsPublicStoragePreparation(context, retry = false)
        if (!needed) {
            val paths = context.getSharedPreferences(PATH_PREFS, Context.MODE_PRIVATE)
            val hasRetained = paths.getStringSet(MIGRATION_RETAINED_KEY, emptySet()).orEmpty().isNotEmpty()
            cleanPreparationCache = CleanPreparationCache(
                rootPath = root.absolutePath,
                layout = layout,
                privateSavesMtime = savesMtime,
                privateBackupsMtime = backupsMtime,
                privateSavesCount = savesCount,
                privateBackupsCount = backupsCount,
                hasRetainedConflicts = hasRetained
            )
        } else {
            cleanPreparationCache = null
        }
        return needed
    }

    @JvmOverloads
    fun needsPublicStoragePreparation(context: Context, retry: Boolean = false): Boolean {
        val root = publicRoot(context) ?: return false
        val paths = context.getSharedPreferences(PATH_PREFS, Context.MODE_PRIVATE)
        val layout = publicLayout(root)
        val preparedRoot = paths.getString(MIGRATION_ROOT_KEY, null) ?: paths.getString("completed_root", null)
        if (preparedRoot != root.absolutePath ||
            layout != paths.getString(MIGRATION_LAYOUT_KEY, "directory,directory,directory") ||
            paths.getString(MIGRATION_STAGING_KEY, null) != paths.getString(MIGRATION_ATTEMPTED_STAGING_KEY, null) ||
            (retry && paths.getBoolean(MIGRATION_INCOMPLETE_KEY, false))
        ) return true
        val retained = paths.getStringSet(MIGRATION_RETAINED_KEY, emptySet()).orEmpty()
        for (name in listOf(SAVES, SAVE_BACKUPS)) {
            val entries = migrationEntries(File(context.filesDir, name))
            if (entries == null) {
                if (!paths.getBoolean(MIGRATION_INCOMPLETE_KEY, false)) return true
                continue
            }
            if (entries.any {
                    !isEmptyDirectory(it) && (retained.isEmpty() || retainedKey(it) !in retained)
                }) return true
        }
        return false
    }

    private fun publicLayout(root: File): String = publicDirectories.joinToString(",") { directoryLayout(File(root, it)) }

    private fun directoryLayout(dir: File): String = when {
        dir.isDirectory && dir.canWrite() -> "directory"
        dir.isDirectory -> "read-only"
        exists(dir) -> "blocked"
        else -> "missing"
    }

    private fun migrationEntries(root: File): List<File>? =
        if (!exists(root)) emptyList() else root.listFiles()?.filterNot {
            // An interrupted public-to-private transfer can leave a partial copy here.
            it.name.startsWith(".migrated-") || it.name.startsWith(MIGRATION_STAGING_PREFIX)
        }

    private fun isEmptyDirectory(file: File): Boolean =
        Files.isDirectory(file.toPath(), LinkOption.NOFOLLOW_LINKS) && file.list()?.isEmpty() == true

    private fun isNoMediaOnlyDirectory(file: File): Boolean {
        if (!isRealDirectory(file)) return false
        val children = file.listFiles() ?: return false
        return children.size == 1 && isNoMediaRegularFile(children[0])
    }

    private fun isEmptyOrNoMediaOnlyDirectory(file: File): Boolean =
        isEmptyDirectory(file) || isNoMediaOnlyDirectory(file)

    private fun retainedKey(source: File): String {
        val digest = MessageDigest.getInstance("SHA-256")
        fun add(value: String) {
            digest.update(value.toByteArray(Charsets.UTF_8))
            digest.update(0)
        }
        fun visit(file: File) {
            add(file.name)
            when {
                Files.isSymbolicLink(file.toPath()) -> add("link")
                file.isDirectory -> {
                    add("directory")
                    val children = file.listFiles()
                    if (children == null) add("unreadable") else children.sortedBy { it.name }.forEach(::visit)
                    add("end")
                }
                file.isFile -> {
                    val attributes = runCatching {
                        Files.readAttributes(file.toPath(), "unix:size,lastModifiedTime,ctime,ino", LinkOption.NOFOLLOW_LINKS)
                    }.getOrNull()
                    if (attributes == null) add("file:${file.length()}:${file.lastModified()}")
                    else add("file:${attributes["size"]}:${attributes["lastModifiedTime"]}:${attributes["ctime"]}:${attributes["ino"]}")
                }
                else -> add(if (exists(file)) "other" else "absent")
            }
        }
        add(source.parentFile!!.name)
        visit(source)
        return Base64.getEncoder().encodeToString(digest.digest())
    }

    @Synchronized
    fun consumePublicStorageFailureNotice(context: Context): Boolean {
        val paths = context.getSharedPreferences(PATH_PREFS, Context.MODE_PRIVATE)
        if (paths.getBoolean(MIGRATION_NOTICE_KEY, false)) return false
        if (!paths.edit().putBoolean(MIGRATION_NOTICE_KEY, true).commit()) {
            Log.w("AppStorage", "Could not persist the incomplete migration notice")
        }
        return true
    }

    fun hasPendingPublicStorageFailureNotice(context: Context): Boolean {
        val root = publicRoot(context) ?: return false
        val paths = context.getSharedPreferences(PATH_PREFS, Context.MODE_PRIVATE)
        return paths.getString(MIGRATION_ROOT_KEY, null) == root.absolutePath &&
            paths.getBoolean(MIGRATION_INCOMPLETE_KEY, false) &&
            !paths.getBoolean(MIGRATION_NOTICE_KEY, false)
    }

    data class MigrationProgress(val itemName: String, val percent: Int)

    @JvmOverloads
    fun preparePublicStorage(context: Context, onProgress: (MigrationProgress) -> Unit = {}): Boolean =
        preparePublicStorage(context, retry = false, onProgress = onProgress)

    @Synchronized
    fun preparePublicStorage(context: Context, retry: Boolean, onProgress: (MigrationProgress) -> Unit): Boolean {
        invalidateStoragePreparationCache()
        val shared = publicRoot(context) ?: return true
        val games = File(shared, GAMES)
        val backup = File(shared, SAVE_BACKUPS)
        val saves = File(shared, SAVES)
        val paths = context.getSharedPreferences(PATH_PREFS, Context.MODE_PRIVATE)
        val previousRoot = paths.getString(MIGRATION_ROOT_KEY, null)
        val previousLayout = publicDirectories.zip(paths.getString(MIGRATION_LAYOUT_KEY, null)?.split(',').orEmpty()).toMap()
        val previousRetained = if (!retry && previousRoot == shared.absolutePath &&
            paths.getString(MIGRATION_ATTEMPTED_STAGING_KEY, null) == paths.getString(MIGRATION_STAGING_KEY, null)
        ) paths.getStringSet(MIGRATION_RETAINED_KEY, emptySet()).orEmpty() else emptySet()
        val preMarkedDirs = LinkedHashSet<File>()
        var complete = (games.isDirectory || games.mkdirs()) && games.canWrite()
        if (isUsingDefaultSharedStorageDirectory(context) &&
            shared.isDirectory && shared.canWrite() &&
            ensureNoMediaMarkerOnly(shared, touchExisting = false) == NoMediaMarkerStatus.CREATED
        ) {
            preMarkedDirs.add(shared)
        }
        if (games.isDirectory && games.canWrite() &&
            ensureNoMediaMarkerOnly(games, touchExisting = false) == NoMediaMarkerStatus.CREATED
        ) {
            preMarkedDirs.add(games)
        }
        val retained = mutableSetOf<String>()
        fun recordAttempt(): Boolean {
            val editor = paths.edit().putString(MIGRATION_ROOT_KEY, shared.absolutePath)
                .putString(MIGRATION_LAYOUT_KEY, publicLayout(shared))
                .putBoolean(MIGRATION_INCOMPLETE_KEY, !complete)
                .putStringSet(MIGRATION_RETAINED_KEY, retained)
                .putString(MIGRATION_ATTEMPTED_STAGING_KEY, paths.getString(MIGRATION_STAGING_KEY, null))
            if (complete || retry || previousRoot != shared.absolutePath) {
                editor.putBoolean(MIGRATION_NOTICE_KEY, false)
            }
            val saved = editor.commit()
            return complete && saved
        }
        var stagingReady = true
        paths.getString(MIGRATION_STAGING_KEY, null)?.let { path ->
            val staging = File(path)
            try {
                if (listOf(games, backup, saves).any { it == staging.parentFile } &&
                    staging.name.startsWith(MIGRATION_STAGING_PREFIX)
                ) deleteStaging(staging)
                forgetStaging(paths)
            } catch (e: IOException) {
                Log.w("AppStorage", "Could not remove interrupted migration staging", e)
                stagingReady = false
                complete = false
            }
        }
        val entriesToMove = mutableListOf<Pair<File, File>>()
        fun queueRoot(source: File, target: File) {
            val canSkip = previousRetained.isNotEmpty() && previousLayout[target.name] == directoryLayout(target)
            val targetReady = (target.isDirectory || target.mkdirs()) && target.canWrite()
            if (!targetReady) complete = false
            if (targetReady &&
                ensureNoMediaMarkerOnly(target, touchExisting = false) == NoMediaMarkerStatus.CREATED
            ) {
                preMarkedDirs.add(target)
            }
            val entries = migrationEntries(source)
            if (entries == null) {
                complete = false
                return
            }
            for (entry in entries) {
                val destination = File(target, entry.name)
                val blocked = !targetReady || !stagingReady
                val key = if (blocked || canSkip) retainedKey(entry) else null
                if (key != null && (blocked || (canSkip && key in previousRetained))) {
                    retained.add(key)
                    complete = false
                } else {
                    entriesToMove.add(entry to destination)
                }
            }
        }
        queueRoot(File(context.filesDir, SAVES), saves)
        queueRoot(File(context.filesDir, SAVE_BACKUPS), backup)
        entriesToMove.forEachIndexed { index, (entry, destination) ->
            var lastPercent = -1
            fun report(fraction: Double) {
                val percent = ((index + fraction) * 100 / entriesToMove.size).toInt()
                if (percent > lastPercent) {
                    lastPercent = percent
                    onProgress(MigrationProgress(entry.name, percent))
                }
            }
            report(0.0)
            val moved = try {
                if (destination.isDirectory && isEmptyDirectory(entry)) {
                    Files.deleteIfExists(entry.toPath())
                    true
                } else migrateEntry(entry, destination, paths, ::report)
            } catch (e: IOException) {
                Log.w("AppStorage", "Could not migrate $entry", e)
                false
            } catch (e: SecurityException) {
                Log.w("AppStorage", "Could not migrate $entry", e)
                false
            }
            if (!moved) {
                retained.add(retainedKey(entry))
                complete = false
            }
            report(1.0)
        }
        val sharedBackfilledBefore = isRootBackfilled(context, shared)
        backfillNoMediaIfNeeded(context)
        if (sharedBackfilledBefore) {
            val (excludedPrefixes, exactExcluded) = collectNoMediaExclusions(context)
            walkSharedNoMedia(
                context = context,
                sharedRoot = shared,
                excludedPrefixes = excludedPrefixes,
                exactExcluded = exactExcluded,
                touchExisting = false,
                rescanExisting = false,
                dirsToScan = preMarkedDirs
            )
            if (preMarkedDirs.isNotEmpty()) {
                triggerMediaScan(context, preMarkedDirs)
            }
        }
        return recordAttempt()
    }

    /** Explicit moves include the installed games that automatic preparation deliberately leaves alone. */
    data class ManualResult(val message: Int, val detail: String = "")

    private class Transfer(val from: File, val to: File, val game: Boolean) {
        var staging: File? = null
    }

    fun migrateManually(context: Context, toPublic: Boolean, progress: (MigrationProgress) -> Unit): ManualResult =
        WebDavSaveSync.withCrossProcessSyncLock(context) {
            synchronized(this) { moveManagedData(context, toPublic, progress) }
        }

    private fun moveManagedData(
        context: Context, toPublic: Boolean, progress: (MigrationProgress) -> Unit
    ): ManualResult {
        val shared = sharedStorageDirectory(context)
        val privateGames = File(privateGamesPath(context))
        val privateRoots = (mountedLegacyGameRoots(context) + File(context.filesDir, GAMES) + privateGames)
            .distinctBy { resolveCanonicalOrNormalizedPath(it) }
        val publicGames = File(shared, GAMES)
        val unavailable = ManualResult(R.string.manual_storage_unavailable)
        if (!hasPermission(context) || !isSharedStorageMounted(shared) ||
            Files.isSymbolicLink(shared.toPath()) || (!toPublic && !isRealDirectory(shared))
        ) return unavailable
        val sharedPath = resolveCanonicalOrNormalizedPath(shared)
        for (root in privateRoots + context.filesDir) {
            val privatePath = resolveCanonicalOrNormalizedPath(root)
            if (sharedPath.startsWith(privatePath) || privatePath.startsWith(sharedPath)) return unavailable
        }

        val transfers = mutableListOf<Transfer>()
        val names = mutableSetOf<Pair<File, String>>()
        fun conflict(file: File) = ManualResult(R.string.manual_storage_conflict, file.name)
        fun queue(from: File, to: File, game: Boolean): ManualResult? {
            if (!exists(from)) return null
            if (!isRealDirectory(from) || (exists(to) && !isRealDirectory(to))) return unavailable
            val entries = from.listFiles() ?: return unavailable
            val existing = if (exists(to)) to.list()?.groupBy(::gameDirectoryKey) ?: return unavailable else emptyMap()
            for (entry in entries) {
                if (entry.name.startsWith(".")) continue
                if (Files.isSymbolicLink(entry.toPath())) return conflict(entry)
                // External app files can also contain Pictures, downloads and other unrelated data.
                if (game && !isDetectedGameDirectory(entry)) continue
                if (isEmptyOrNoMediaOnlyDirectory(entry)) continue
                val key = gameDirectoryKey(entry.name)
                if (!names.add(to to key) || existing[key].orEmpty().any { it != entry.name }) return conflict(entry)
                val target = File(to, entry.name)
                if (exists(target) && !isEmptyOrNoMediaOnlyDirectory(target) &&
                    !sameContents(entry, target) {}
                ) return conflict(entry)
                transfers.add(Transfer(entry, target, game))
            }
            return null
        }
        if (toPublic) {
            for (root in privateRoots) queue(root, publicGames, true)?.let { return it }
        } else {
            queue(publicGames, privateGames, true)?.let { return it }
            // A second private volume with the same title would shadow the migrated copy.
            for (root in privateRoots) {
                if (resolveCanonicalOrNormalizedPath(root) == resolveCanonicalOrNormalizedPath(privateGames)) continue
                if (!exists(root)) continue
                if (!isRealDirectory(root)) return unavailable
                for (name in root.list() ?: return unavailable) {
                    if ((privateGames to gameDirectoryKey(name)) in names) return conflict(File(root, name))
                }
            }
        }
        for (group in listOf(SAVES, SAVE_BACKUPS)) {
            val privateDir = File(context.filesDir, group)
            val publicDir = File(shared, group)
            val issue = if (toPublic) queue(privateDir, publicDir, false) else queue(publicDir, privateDir, false)
            if (issue != null) return issue
        }
        if (transfers.isEmpty()) return ManualResult(R.string.manual_storage_empty)
        if (toPublic) {
            for (dir in listOf(publicGames, File(shared, SAVES), File(shared, SAVE_BACKUPS))) {
                if (!exists(dir)) dir.mkdirs()
                if (!isRealDirectory(dir) || !dir.canWrite()) return unavailable
                ensureNoMediaMarkerOnly(dir, touchExisting = false)
            }
        }
        // Stage on the destination volume. Nothing is removed until the entire batch has
        // been verified, published and the new storage preference has been persisted.
        try {
            for ((index, move) in transfers.withIndex()) {
                val (source, target) = move.from to move.to
                progress(MigrationProgress(source.name, index * 90 / transfers.size))
                if (exists(target) && !isEmptyOrNoMediaOnlyDirectory(target)) continue
                val parent = target.parentFile!!
                if (!exists(parent)) parent.mkdirs()
                if (!isRealDirectory(parent)) return unavailable
                val staging = createStaging(parent, null)
                move.staging = staging
                val copy = File(staging, "data")
                val bytes = entrySize(source).coerceAtLeast(1L).toDouble() * 2
                var done = 0L
                var last = -1
                val update: (Int) -> Unit = { n ->
                    done += n
                    val percent = ((index + (done / bytes).coerceAtMost(1.0)) * 90 / transfers.size).toInt()
                    if (percent != last) {
                        progress(MigrationProgress(source.name, percent))
                        last = percent
                    }
                }
                copyEntry(source, copy, update)
                if (!sameContents(source, copy, update)) throw IOException("Verification failed for $source")
            }
            if (!hasPermission(context) || sharedStorageDirectory(context) != shared ||
                !isSharedStorageMounted(shared)
            ) return unavailable
            for (move in transfers) {
                val staging = move.staging ?: continue
                val target = move.to
                if (exists(target)) {
                    if (!isEmptyOrNoMediaOnlyDirectory(target)) return conflict(target)
                    if (isNoMediaOnlyDirectory(target)) Files.delete(File(target, NOMEDIA).toPath())
                    Files.delete(target.toPath())
                }
                Files.move(File(staging, "data").toPath(), target.toPath())
            }
            val paths = context.getSharedPreferences(PATH_PREFS, Context.MODE_PRIVATE).edit()
            for (move in transfers) {
                if (move.game) paths.putString(move.from.absolutePath, move.to.absolutePath)
            }
            if (!paths.commit()) throw IOException("Cannot record moved paths")
            AppSettings.commitMigratedStorage(context, toPublic)
            var retained = 0
            for ((index, move) in transfers.withIndex()) {
                progress(MigrationProgress(move.from.name, 90 + index * 10 / transfers.size))
                try {
                    // A public directory may have been edited externally during another copy.
                    if (sameContents(move.from, move.to) {}) retireEntry(move.from) else retained++
                } catch (e: IOException) {
                    Log.w("AppStorage", "Keeping source after migration", e)
                    retained++
                }
            }
            progress(MigrationProgress(transfers.last().from.name, 100))
            return if (retained == 0) ManualResult(R.string.manual_storage_done, transfers.size.toString())
            else ManualResult(R.string.manual_storage_retained, retained.toString())
        } finally {
            for (move in transfers) move.staging?.let { runCatching { deleteStaging(it) } }
            invalidateStoragePreparationCache()
        }
    }

    @JvmStatic
    @Throws(IOException::class)
    fun migrateEntry(source: File, destination: File): Boolean = migrateEntry(source, destination, null) {}

    private fun migrateEntry(
        source: File,
        destination: File,
        paths: SharedPreferences?,
        report: (Double) -> Unit
    ): Boolean {
        if (!exists(source)) return true
        if (Files.isSymbolicLink(source.toPath())) return false
        fun byteProgress(passes: Int): (Int) -> Unit {
            val total = (entrySize(source).toDouble() * passes).coerceAtLeast(1.0)
            var processed = 0L
            return { count ->
                processed += count
                report((processed / total * 0.99).coerceAtMost(0.99))
            }
        }
        val replaceEmptyDirectory = source.isDirectory && isEmptyOrNoMediaOnlyDirectory(destination)
        val alreadyCopied = !replaceEmptyDirectory && exists(destination)
        if (alreadyCopied && !sameContents(source, destination, byteProgress(1))) return false
        if (!alreadyCopied) {
            val sameFileStore = runCatching {
                Files.getFileStore(source.toPath()) == Files.getFileStore(destination.parentFile!!.toPath())
            }.getOrDefault(false)
            if (!replaceEmptyDirectory && sameFileStore) {
                try {
                    Files.move(source.toPath(), destination.toPath())
                    return true
                } catch (e: IOException) {
                    if (exists(destination) || !exists(source)) throw e
                }
            }
            val staging = createStaging(destination.parentFile!!, paths)
            try {
                val copied = File(staging, "data")
                val countBytes = byteProgress(2)
                copyEntry(source, copied, countBytes)
                if (!sameContents(source, copied, countBytes)) return false
                if (replaceEmptyDirectory) {
                    if (isNoMediaOnlyDirectory(destination)) {
                        Files.deleteIfExists(File(destination, NOMEDIA).toPath())
                    }
                    Files.move(copied.toPath(), destination.toPath(), StandardCopyOption.ATOMIC_MOVE)
                } else {
                    Files.move(copied.toPath(), destination.toPath())
                }
            } finally {
                deleteStaging(staging)
                if (paths != null) forgetStaging(paths)
            }
        }
        retireEntry(source)
        return true
    }

    private fun retireEntry(source: File) {
        val retired = Files.createTempDirectory(source.parentFile!!.toPath(), ".migrated-").toFile()
        try {
            Files.move(source.toPath(), File(retired, "data").toPath())
        } finally {
            deleteStaging(retired)
        }
    }

    private fun exists(file: File): Boolean = Files.exists(file.toPath(), LinkOption.NOFOLLOW_LINKS)

    private fun createStaging(parent: File, paths: SharedPreferences?): File {
        if (paths == null) return Files.createTempDirectory(parent.toPath(), MIGRATION_STAGING_PREFIX).toFile()
        val staging = File(parent, MIGRATION_STAGING_PREFIX + UUID.randomUUID())
        if (exists(staging) || paths.contains(MIGRATION_STAGING_KEY) ||
            !paths.edit().putString(MIGRATION_STAGING_KEY, staging.absolutePath).commit()
        ) throw IOException("Could not record migration staging")
        try {
            Files.createDirectory(staging.toPath())
        } catch (e: IOException) {
            forgetStaging(paths)
            throw e
        }
        return staging
    }

    private fun forgetStaging(paths: SharedPreferences) {
        if (!paths.edit().remove(MIGRATION_STAGING_KEY).commit()) throw IOException("Could not clear migration staging")
    }

    private fun deleteStaging(file: File) {
        if (Files.isDirectory(file.toPath(), LinkOption.NOFOLLOW_LINKS)) {
            for (child in file.listFiles() ?: throw IOException("Cannot list $file")) deleteStaging(child)
        }
        Files.deleteIfExists(file.toPath())
    }

    private fun entrySize(file: File): Long = when {
        Files.isSymbolicLink(file.toPath()) -> 0L
        file.isDirectory -> file.listFiles()?.sumOf(::entrySize) ?: 0L
        else -> file.length()
    }

    private fun copyEntry(source: File, destination: File, onBytes: (Int) -> Unit) {
        when {
            Files.isSymbolicLink(source.toPath()) -> throw IOException("Unexpected symbolic link: $source")
            source.isDirectory -> {
                Files.createDirectory(destination.toPath())
                for (child in source.listFiles() ?: throw IOException("Cannot list $source")) {
                    copyEntry(child, File(destination, child.name), onBytes)
                }
                destination.setLastModified(source.lastModified())
            }
            source.isFile -> {
                source.inputStream().use { input ->
                    Files.newOutputStream(destination.toPath(), StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE).use { output ->
                        val buffer = ByteArray(65536)
                        while (true) {
                            val count = input.read(buffer)
                            if (count == -1) break
                            output.write(buffer, 0, count)
                            onBytes(count)
                        }
                    }
                }
                destination.setLastModified(source.lastModified())
            }
            else -> throw IOException("Cannot copy $source")
        }
    }

    private fun sameContents(first: File, second: File, onBytes: (Int) -> Unit): Boolean {
        if (Files.isSymbolicLink(first.toPath()) || Files.isSymbolicLink(second.toPath())) return false
        if (first.isDirectory && second.isDirectory) {
            val children = first.listFiles()?.filterNot { isNoMediaRegularFile(it) } ?: return false
            val others = second.listFiles()?.filterNot { isNoMediaRegularFile(it) }?.mapTo(HashSet()) { it.name } ?: return false
            return children.size == others.size && children.all {
                it.name in others && sameContents(it, File(second, it.name), onBytes)
            }
        }
        if (!first.isFile || !second.isFile || first.length() != second.length()) return false
        return DataInputStream(first.inputStream().buffered()).use { a ->
            DataInputStream(second.inputStream().buffered()).use { b ->
                val expected = ByteArray(65536)
                val actual = ByteArray(expected.size)
                var left = first.length()
                while (left > 0) {
                    val count = minOf(left, expected.size.toLong()).toInt()
                    a.readFully(expected, 0, count)
                    b.readFully(actual, 0, count)
                    if (!expected.contentEquals(actual)) return false
                    left -= count
                    onBytes(count)
                }
                a.read() == -1 && b.read() == -1
            }
        }
    }
}
