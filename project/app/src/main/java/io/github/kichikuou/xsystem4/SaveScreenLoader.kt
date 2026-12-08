package io.github.kichikuou.xsystem4

import android.app.Activity
import android.util.Log
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File

internal class SaveScreenLoader(private val scope: CoroutineScope) {
    companion object {
        private val diskLock = Mutex()
    }

    private var job: Job? = null
    val isLoading: Boolean get() = job?.isActive == true

    fun <T> load(read: () -> T, render: (T) -> Unit, onError: () -> Unit) {
        job?.cancel()
        job = scope.launch {
            val result = try {
                withContext(Dispatchers.IO) { diskLock.withLock { read() } }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                Log.e("SaveScreenLoader", "Could not load save screen", e)
                onError()
                return@launch
            }
            render(result)
        }
    }

    suspend fun awaitLatest() {
        while (true) {
            val pending = job ?: return
            pending.join()
            if (pending === job) return
        }
    }
}

data class SaveTargets(val all: List<SaveTarget>, val selected: SaveTarget)

/**
 * Fast-path target resolution when opening SaveManager / GameModifier directly for a known
 * save directory (e.g. from GameHubActivity): avoids scanning all installed games on disk
 * until the user actually opens the switcher.
 */
fun resolveDirectSaveTarget(
    activity: Activity,
    scopedGameId: String?,
    preferredDirName: String?,
    resolveInstallAlias: Boolean
): SaveTarget? {
    val preferred = preferredDirName?.takeIf { it.isNotBlank() } ?: return null
    val preferredBaseName = preferred.removeSuffix(Item.DAISENGOKU_SAVE_DIR_SUFFIX)
    val cachedPair = LauncherActivity.peekSavedGameListSnapshot(activity)
    if (cachedPair != null) {
        val (_, cachedItems) = cachedPair
        var aliasMatch: SaveTarget? = null
        var alternateBootOwner: File? = null
        for (item in cachedItems) {
            val saveDir = item.savedir ?: Item.resolveSaveDir(activity, item.path)
            val saveKey = saveDir.name
            if (saveKey == preferred) {
                saveDir.mkdirs()
                return SaveTarget(saveKey, saveKey, saveDir, item.path)
            }
            if (resolveInstallAlias && aliasMatch == null && item.path.name == preferred) {
                aliasMatch = SaveTarget(saveKey, saveKey, saveDir, item.path)
            }
            if (alternateBootOwner == null &&
                saveKey.removeSuffix(Item.DAISENGOKU_SAVE_DIR_SUFFIX) == preferredBaseName
            ) {
                alternateBootOwner = item.path
            }
        }
        if (aliasMatch != null) {
            aliasMatch.saveDir.mkdirs()
            return aliasMatch
        }
        if (alternateBootOwner != null) {
            val directSaveDir = AppStorage.saveDir(activity, preferred)
            if (directSaveDir.isDirectory &&
                !GameCatalog.isAmbiguousOkusamaSaveDir(alternateBootOwner, preferred, directSaveDir, preferred)
            ) {
                return SaveTarget(preferred, preferred, directSaveDir, alternateBootOwner)
            }
            return null
        }
    }

    val gameRoots = AppStorage.gameScanRoots(activity)
    val extDir = gameRoots.firstNotNullOfOrNull { root ->
        File(root, preferred).takeIf { it.isDirectory }
            ?: if (preferredBaseName != preferred) File(root, preferredBaseName).takeIf { it.isDirectory } else null
    }
    if (extDir != null) {
        val saveDir = Item.resolveSaveDir(activity, extDir)
        if (saveDir.name == preferred || resolveInstallAlias) {
            saveDir.mkdirs()
            return SaveTarget(saveDir.name, saveDir.name, saveDir, extDir)
        }
        // Installed game matches preferredBaseName, but its active boot entry uses the sibling save
        // folder (e.g., Sengoku Rance vanilla <-> DaiSengoku): preserve extDir instead of returning null.
        val directSaveDir = AppStorage.saveDir(activity, preferred)
        if (directSaveDir.isDirectory &&
            !GameCatalog.isAmbiguousOkusamaSaveDir(extDir, preferred, directSaveDir, preferred)
        ) {
            return SaveTarget(preferred, preferred, directSaveDir, extDir)
        }
        return null
    }

    // Never return an orphan target (externalGameDir = null) when linked directories exist and no
    // exact install match was found: fall back to full discoverSaveTargets() to resolve linked installs.
    if (LinkedGameStorage.getEntries(activity).isNotEmpty()) {
        return null
    }

    val directSaveDir = AppStorage.saveDir(activity, preferred)
    if (directSaveDir.isDirectory &&
        !GameCatalog.isAmbiguousOkusamaSaveDir(null, preferred, directSaveDir, preferred)
    ) {
        return SaveTarget(preferred, preferred, directSaveDir, null)
    }

    // Also allow instant open when scopedGameId matches the preferred default save dir name
    // (e.g., opening SaveManager on an uninstalled built-in game).
    if (!scopedGameId.isNullOrBlank()) {
        val desc = GameCatalog.descriptorFor(activity, scopedGameId, cachedPair?.first)
        if (desc.defaultDirName == preferred) {
            directSaveDir.mkdirs()
            return SaveTarget(preferred, preferred, directSaveDir, extDir)
        }
    }
    return null
}

@JvmOverloads
fun discoverSaveTargets(
    activity: Activity,
    scopedGameId: String?,
    preferredDirName: String?,
    resolveInstallAlias: Boolean,
    cachedItemsOverride: List<Item>? = null,
    cachedGameListOverride: GameList? = null
): SaveTargets {
    val gameRoots = AppStorage.gameScanRoots(activity)
    fun findGameDir(vararg names: String): File? = gameRoots.firstNotNullOfOrNull { root ->
        names.firstNotNullOfOrNull { name -> File(root, name).takeIf { it.isDirectory } }
    }

    val found = LinkedHashMap<String, SaveTarget>()
    var resolvedPreferredDirName = preferredDirName
    var exactPreferredMatched = false
    var scopedDefaultDirName: String? = null

    val snapshotPair = if (cachedItemsOverride != null) {
        cachedGameListOverride to cachedItemsOverride
    } else {
        LauncherActivity.peekSavedGameListSnapshot(activity)
    }
    var ownedGameList: GameList? = null
    val effectiveGameList: GameList?
    val itemsToInspect: List<Item>
    if (snapshotPair != null) {
        effectiveGameList = snapshotPair.first
        itemsToInspect = snapshotPair.second
    } else {
        val created = GameList(activity)
        ownedGameList = created
        effectiveGameList = created
        itemsToInspect = created.snapshotItems()
    }

    val gameDirBySaveBase = HashMap<String, File>()
    try {
        for (item in itemsToInspect) {
            val saveDir = item.savedir ?: Item.resolveSaveDir(activity, item.path)
            val saveKey = saveDir.name
            saveDir.mkdirs()
            gameDirBySaveBase.putIfAbsent(saveKey.removeSuffix(Item.DAISENGOKU_SAVE_DIR_SUFFIX), item.path)
            if (preferredDirName != null && saveKey == preferredDirName) {
                resolvedPreferredDirName = saveKey
                exactPreferredMatched = true
            } else if (resolveInstallAlias && !exactPreferredMatched && preferredDirName != null && item.path.name == preferredDirName) {
                resolvedPreferredDirName = saveKey
            }
            found[saveKey] = SaveTarget(
                displayName = saveKey,
                dirName = saveKey,
                saveDir = saveDir,
                externalGameDir = item.path
            )
        }

        AppStorage.saveRoots(activity).flatMap { it.listFiles().orEmpty().asList() }
            .filter { it.isDirectory && !it.name.startsWith('.') && it == AppStorage.saveDir(activity, it.name) }
            .forEach { dir ->
                if (!found.containsKey(dir.name)) {
                    val baseGameName = dir.name.removeSuffix(Item.DAISENGOKU_SAVE_DIR_SUFFIX)
                    val extDir = findGameDir(dir.name, baseGameName) ?: gameDirBySaveBase[baseGameName]
                    found[dir.name] = SaveTarget(
                        displayName = dir.name,
                        dirName = dir.name,
                        saveDir = dir,
                        externalGameDir = extDir
                    )
                }
            }

        val gid = scopedGameId
        if (!gid.isNullOrBlank()) {
            var hasNonAmbiguousTarget = false
            val iter = found.entries.iterator()
            while (iter.hasNext()) {
                val entry = iter.next().value
                val isPreferred = entry.dirName == resolvedPreferredDirName || entry.dirName == preferredDirName
                val matchesScope = GameCatalog.matchesScopedSaveDirectory(
                    scopedGameId = gid,
                    gameDir = entry.externalGameDir,
                    dirName = entry.dirName,
                    saveDir = entry.saveDir,
                    displayName = entry.displayName
                )
                if (!matchesScope && !isPreferred) {
                    iter.remove()
                } else if (isPreferred || !GameCatalog.isAmbiguousOkusamaSaveDir(
                        gameDir = entry.externalGameDir,
                        dirName = entry.dirName,
                        saveDir = entry.saveDir,
                        displayName = entry.displayName
                    )
                ) {
                    hasNonAmbiguousTarget = true
                }
            }
            if (!hasNonAmbiguousTarget) {
                val desc = GameCatalog.descriptorFor(activity, gid, effectiveGameList)
                scopedDefaultDirName = desc.defaultDirName
                if (!found.containsKey(desc.defaultDirName)) {
                    val defaultDir = AppStorage.saveDir(activity, desc.defaultDirName)
                    defaultDir.mkdirs()
                    val extDir = findGameDir(desc.defaultDirName)
                    found[desc.defaultDirName] = SaveTarget(
                        displayName = desc.defaultDirName,
                        dirName = desc.defaultDirName,
                        saveDir = defaultDir,
                        externalGameDir = extDir
                    )
                }
            }
        } else if (found.isEmpty()) {
            val defaultDir = AppStorage.saveDir(activity, "Rance10")
            defaultDir.mkdirs()
            val extDir = findGameDir("Rance10")
            found["Rance10"] = SaveTarget(
                displayName = "Rance10",
                dirName = "Rance10",
                saveDir = defaultDir,
                externalGameDir = extDir
            )
        }
    } finally {
        ownedGameList?.close()
    }

    val targets = found.values.toList()
    val currentTarget = targets.firstOrNull { it.dirName == resolvedPreferredDirName }
        ?: targets.firstOrNull { it.dirName == preferredDirName }
        ?: scopedDefaultDirName?.let { def -> targets.firstOrNull { it.dirName == def } }
        ?: targets.firstOrNull {
            !GameCatalog.isAmbiguousOkusamaSaveDir(it.externalGameDir, it.dirName, it.saveDir, it.displayName)
        }
        ?: targets.first()
    return SaveTargets(targets, currentTarget)
}
