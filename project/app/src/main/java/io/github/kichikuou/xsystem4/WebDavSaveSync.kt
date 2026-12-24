package io.github.kichikuou.xsystem4

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.charset.StandardCharsets
import java.nio.file.Files
import java.security.KeyStore
import java.security.MessageDigest
import java.text.SimpleDateFormat
import java.util.Base64
import java.util.Date
import java.util.Locale
import java.util.UUID
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

private fun ByteArray.digestHex(): String {
    val digits = "0123456789abcdef"
    return buildString(size * 2) {
        for (byte in this@digestHex) {
            val value = byte.toInt() and 0xff
            append(digits[value ushr 4])
            append(digits[value and 0xf])
        }
    }
}

private fun sha256Hex(bytes: ByteArray): String =
    MessageDigest.getInstance("SHA-256").digest(bytes).digestHex()

data class WebDavConfig @JvmOverloads constructor(
    val enabled: Boolean = false,
    val autoSync: Boolean = true,
    val serverUrl: String = "",
    val username: String = "",
    val password: String = "",
    val remotePath: String = DEFAULT_REMOTE_PATH,
    val lastSyncTimeMs: Long = 0L,
    val syncAllGames: Boolean = true,
    val selectedGames: Set<String> = emptySet(),
    val protocol: SyncProtocol = SyncProtocol.WEBDAV,
    val smbDomain: String = "",
    val sshPrivateKey: String = "",
    val tlsInsecure: Boolean = false
) {
    companion object {
        const val DEFAULT_REMOTE_PATH = "/AliceHub/Saves"
    }

    val isConfigured: Boolean
        get() = serverUrl.isNotBlank()

    val isActive: Boolean
        get() = enabled && isConfigured

    val isAutoSyncActive: Boolean
        get() = isActive && autoSync

    fun shouldSyncGame(gameKey: String): Boolean =
        syncAllGames || selectedGames.contains(gameKey)

    fun normalizedServerUrl(): String =
        protocol.normalizeServerUrl(serverUrl)

    fun normalizedRemotePath(): String =
        WebDavClient.normalizeRemotePath(remotePath.ifBlank { DEFAULT_REMOTE_PATH })

    fun serverFingerprint(): String {
        val key = if (protocol == SyncProtocol.WEBDAV) {
            "${WebDavClient.normalizeServerUrl(serverUrl)}|${username.trim()}|${normalizedRemotePath()}"
        } else {
            "${protocol.id}|${normalizedServerUrl()}|${username.trim()}|${smbDomain.trim()}|${normalizedRemotePath()}"
        }
        return sha256Hex(key.toByteArray(StandardCharsets.UTF_8)).take(16)
    }
}

/**
 * Thread-safe cancellation gate that aborts active network I/O and guarantees no further local
 * save file mutations can occur once [cancel] returns.
 */
class WebDavCancelHandle {
    private val cancelled = AtomicBoolean(false)
    private val writeGate = Any()
    private var writesDisallowed = false
    private val activeClient = AtomicReference<RemoteSaveTransport?>(null)

    val isCancelled: Boolean
        get() = cancelled.get()

    internal fun attach(client: RemoteSaveTransport) {
        activeClient.set(client)
        if (cancelled.get()) {
            client.cancel()
        }
    }

    internal fun detach(client: RemoteSaveTransport) {
        activeClient.compareAndSet(client, null)
    }

    fun cancel() {
        cancelled.set(true)
        synchronized(writeGate) {
            writesDisallowed = true
        }
        activeClient.get()?.cancel()
    }

    internal fun runWriteIfActive(block: () -> Unit): Boolean {
        synchronized(writeGate) {
            if (writesDisallowed || cancelled.get()) return false
            block()
            return true
        }
    }
}

object WebDavSaveSync {
    private const val TAG = "WebDavSaveSync"
    private const val CONFIG_FILE_NAME = ".webdav_sync_config.json"
    private const val PENDING_UPLOAD_FILE = ".webdav_pending_upload"
    private const val SYNC_LOCK_FILE_NAME = "webdav_sync.lock"
    private const val STATE_DIR_NAME = "webdav_sync_state"
    private const val KEYSTORE_ALIAS = "alicehub_webdav_aes_v1"
    private const val MAX_SCAN_DEPTH = 16

    enum class Mode { TWO_WAY, UPLOAD_ONLY }

    data class Summary(
        var pulled: Int = 0,
        var pushed: Int = 0,
        var conflicts: Int = 0,
        var skipped: Int = 0
    ) {
        fun merge(other: Summary) {
            pulled += other.pulled
            pushed += other.pushed
            conflicts += other.conflicts
            skipped += other.skipped
        }
    }

    data class ConflictEntry(
        val relativePath: String,
        val localFile: File,
        val conflictFile: File?,
        val localHash: String?,
        val remoteHash: String?,
        val remoteSize: Long
    )

    private data class FileRecord(
        val hash: String,
        val remoteEtag: String?,
        val remoteModified: String?,
        val remoteSize: Long,
        val conflictHashes: List<String>? = null,
        val conflictFile: String? = null
    )

    private val CONFLICT_STAMP_REGEX = Regex("^\\d{8}-\\d{6}(?:-\\d+)?$")

    private val syncLock = Any()
    private var lockOwnerThread: Thread? = null
    private val backgroundExecutor = Executors.newSingleThreadExecutor { r ->
        Thread(r, "AliceHub-WebDavSync").apply { isDaemon = true }
    }

    internal fun <T> withCrossProcessSyncLock(context: Context, action: () -> T): T = synchronized(syncLock) {
        val current = Thread.currentThread()
        if (lockOwnerThread === current) {
            return@synchronized action()
        }
        val appCtx = context.applicationContext ?: context
        val filesDir = appCtx.filesDir
        filesDir.mkdirs()
        val lockFile = File(filesDir, SYNC_LOCK_FILE_NAME)
        RandomAccessFile(lockFile, "rw").use { raf ->
            val fileLock = raf.channel.lock()
            lockOwnerThread = current
            try {
                action()
            } finally {
                lockOwnerThread = null
                try {
                    fileLock.release()
                } catch (_: Throwable) {
                }
            }
        }
    }

    fun loadConfig(context: Context): WebDavConfig =
        loadConfigInternal(context, includePassword = true)

    /**
     * Reads WebDAV configuration metadata (enabled/autoSync/serverUrl/remotePath/selectedGames)
     * without touching AndroidKeyStore password decryption, safe to call on the UI thread.
     */
    fun loadConfigSummary(context: Context): WebDavConfig =
        loadConfigInternal(context, includePassword = false)

    private fun loadConfigInternal(context: Context, includePassword: Boolean): WebDavConfig {
        val file = configFile(context)
        if (!file.isFile) return WebDavConfig()
        return try {
            val json = JSONObject(file.readText(StandardCharsets.UTF_8))
            val password = if (includePassword) {
                val encPass = json.optString("password_enc", "")
                if (encPass.isNotEmpty()) decryptPassword(encPass) else json.optString("password", "")
            } else {
                ""
            }
            val sshKey = if (includePassword) {
                val encKey = json.optString("ssh_private_key_enc", "")
                if (encKey.isNotEmpty()) decryptPassword(encKey) else ""
            } else {
                ""
            }
            val selectedArr = json.optJSONArray("selectedGames")
            val selected = LinkedHashSet<String>()
            if (selectedArr != null) {
                for (i in 0 until selectedArr.length()) {
                    val item = selectedArr.optString(i, "").trim()
                    if (isSafeSegment(item)) selected.add(item)
                }
            }
            val rawUrl = json.optString("serverUrl", "")
            val protoRaw = json.optString("protocol", "")
            val protocol = if (protoRaw.isNotBlank()) SyncProtocol.fromId(protoRaw) else SyncProtocol.fromUrl(rawUrl)
            WebDavConfig(
                enabled = json.optBoolean("enabled", false),
                autoSync = json.optBoolean("autoSync", true),
                serverUrl = rawUrl,
                username = json.optString("username", ""),
                password = password,
                remotePath = json.optString("remotePath", WebDavConfig.DEFAULT_REMOTE_PATH)
                    .ifBlank { WebDavConfig.DEFAULT_REMOTE_PATH },
                lastSyncTimeMs = json.optLong("lastSyncTimeMs", 0L),
                syncAllGames = json.optBoolean("syncAllGames", true),
                selectedGames = selected,
                protocol = protocol,
                smbDomain = json.optString("smbDomain", ""),
                sshPrivateKey = sshKey,
                tlsInsecure = json.optBoolean("tlsInsecure", false)
            )
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to read WebDAV config", t)
            WebDavConfig()
        }
    }

    fun saveConfig(context: Context, config: WebDavConfig) {
        val cleanSelected = config.selectedGames.map { it.trim() }.filter { isSafeSegment(it) }.toSortedSet()
        val normalized = config.copy(
            serverUrl = config.normalizedServerUrl(),
            username = config.username.trim(),
            remotePath = config.normalizedRemotePath().ifEmpty { WebDavConfig.DEFAULT_REMOTE_PATH },
            selectedGames = cleanSelected,
            smbDomain = config.smbDomain.trim()
        )
        val json = JSONObject().apply {
            put("protocol", normalized.protocol.id)
            put("enabled", normalized.enabled)
            put("autoSync", normalized.autoSync)
            put("serverUrl", normalized.serverUrl)
            put("username", normalized.username)
            put("password_enc", encryptPassword(normalized.password))
            put("remotePath", normalized.remotePath)
            put("lastSyncTimeMs", normalized.lastSyncTimeMs)
            put("syncAllGames", normalized.syncAllGames)
            put("selectedGames", JSONArray(normalized.selectedGames.toList()))
            put("smbDomain", normalized.smbDomain)
            put("ssh_private_key_enc", encryptPassword(normalized.sshPrivateKey))
            put("tlsInsecure", normalized.tlsInsecure)
        }
        writeAtomicBytes(configFile(context), json.toString().toByteArray(StandardCharsets.UTF_8))
    }

    fun clearConfig(context: Context) {
        configFile(context).delete()
        pendingUploadFile(context).delete()
    }

    fun availableGameKeys(context: Context, extraSelected: Set<String> = emptySet()): List<String> {
        val appCtx = context.applicationContext ?: context
        val keys = LinkedHashSet<String>()
        for (root in AppStorage.saveRoots(appCtx)) {
            val children = root.listFiles() ?: continue
            for (child in children) {
                if (child.isDirectory && isSafeSegment(child.name) && !child.name.startsWith(".")) {
                    keys.add(child.name)
                }
            }
        }
        for (root in AppStorage.gameScanRoots(appCtx)) {
            val children = root.listFiles() ?: continue
            for (child in children) {
                if (!child.isDirectory || child.name.startsWith(".")) continue
                val saveName = try {
                    Item.resolveSaveDir(appCtx, child).name
                } catch (_: Throwable) {
                    child.name
                }
                if (isSafeSegment(saveName) && !saveName.startsWith(".")) {
                    keys.add(saveName)
                }
            }
        }
        for (sel in extraSelected) {
            if (isSafeSegment(sel) && !sel.startsWith(".")) keys.add(sel)
        }
        return keys.sortedWith(String.CASE_INSENSITIVE_ORDER)
    }

    fun markGameSessionStarted(context: Context, saveDir: File) {
        val config = loadConfigSummary(context)
        if (!config.isAutoSyncActive || !config.shouldSyncGame(saveDir.name)) return
        try {
            val token = UUID.randomUUID().toString()
            val payload = "$token\n${saveDir.absolutePath}"
            writeAtomicBytes(
                pendingUploadFile(context),
                payload.toByteArray(StandardCharsets.UTF_8)
            )
        } catch (_: Throwable) {
        }
    }

    fun triggerBackgroundUploadAsync(context: Context, saveDir: File) {
        val appCtx = context.applicationContext ?: context
        if (!configFile(appCtx).isFile) return
        backgroundExecutor.execute {
            try {
                val config = loadConfig(appCtx)
                if (!config.isAutoSyncActive || !config.shouldSyncGame(saveDir.name)) return@execute
                syncGame(appCtx, saveDir, Mode.UPLOAD_ONLY, configOverride = config)
            } catch (t: Throwable) {
                Log.w(TAG, "Background WebDAV upload failed for ${saveDir.name}: ${t.message}")
            }
        }
    }

    private val flushQueued = AtomicBoolean(false)

    private fun parsePendingMarker(file: File): Pair<String, String>? {
        if (!file.isFile) return null
        val text = try {
            file.readText(StandardCharsets.UTF_8).trim()
        } catch (_: Throwable) {
            return null
        }
        if (text.isEmpty()) return null
        val nl = text.indexOf('\n')
        return if (nl > 0) {
            Pair(text.substring(0, nl).trim(), text.substring(nl + 1).trim())
        } else {
            Pair("", text)
        }
    }

    fun flushPendingExitUploadAsync(context: Context) {
        val appCtx = context.applicationContext ?: context
        val marker = pendingUploadFile(appCtx)
        if (!marker.isFile) return
        if (!flushQueued.compareAndSet(false, true)) return
        backgroundExecutor.execute {
            try {
                // Wait boundedly if :game process is still tearing down SDL on return to hub.
                val deadline = System.currentTimeMillis() + 10_000L
                while (GameCatalog.isGameProcessRunning(appCtx) && System.currentTimeMillis() < deadline) {
                    try {
                        Thread.sleep(200L)
                    } catch (_: InterruptedException) {
                        return@execute
                    }
                }
                if (GameCatalog.isGameProcessRunning(appCtx)) return@execute

                val parsed = parsePendingMarker(marker) ?: return@execute
                val (token, savePath) = parsed
                if (savePath.isEmpty()) {
                    marker.delete()
                    return@execute
                }
                val saveDir = File(savePath)
                if (!saveDir.isDirectory) {
                    marker.delete()
                    return@execute
                }
                val config = loadConfig(appCtx)
                if (!config.isAutoSyncActive || !config.shouldSyncGame(saveDir.name)) {
                    marker.delete()
                    return@execute
                }
                val summary = syncGame(appCtx, saveDir, Mode.UPLOAD_ONLY, configOverride = config)
                Log.i(TAG, "Exit WebDAV upload (${saveDir.name}): pushed=${summary.pushed}, skipped=${summary.skipped}")
                // Delete marker only if no newer session overwrote it during upload.
                val current = parsePendingMarker(marker)
                if (current != null && current.first == token && current.second == savePath) {
                    marker.delete()
                }
            } catch (t: Throwable) {
                Log.w(TAG, "Exit WebDAV upload failed: ${t.message}")
            } finally {
                flushQueued.set(false)
            }
        }
    }

    fun testConnection(config: WebDavConfig) {
        createClient(config).use { client ->
            client.testConnection(config.normalizedRemotePath())
        }
    }

    @JvmOverloads
    fun syncGame(
        context: Context,
        saveDir: File,
        mode: Mode = Mode.TWO_WAY,
        configOverride: WebDavConfig? = null,
        isCancelled: () -> Boolean = { false },
        cancelHandle: WebDavCancelHandle? = null
    ): Summary = withCrossProcessSyncLock(context) {
        val appCtx = context.applicationContext ?: context
        val config = configOverride ?: loadConfig(appCtx)
        if (!config.isConfigured || isCancelled() || cancelHandle?.isCancelled == true) {
            return@withCrossProcessSyncLock Summary()
        }
        createClient(config).use { client ->
            cancelHandle?.attach(client)
            try {
                val summary = syncGameInternal(
                    context = appCtx,
                    client = client,
                    config = config,
                    gameName = saveDir.name,
                    localDir = saveDir,
                    mode = mode,
                    isCancelled = { isCancelled() || cancelHandle?.isCancelled == true },
                    cancelHandle = cancelHandle
                )
                if (!isCancelled() && cancelHandle?.isCancelled != true) {
                    touchLastSyncTime(appCtx, config)
                }
                summary
            } finally {
                cancelHandle?.detach(client)
            }
        }
    }

    @JvmOverloads
    fun syncAll(
        context: Context,
        mode: Mode = Mode.TWO_WAY,
        configOverride: WebDavConfig? = null,
        isCancelled: () -> Boolean = { false },
        onProgress: ((current: Int, total: Int, gameName: String) -> Unit)? = null,
        cancelHandle: WebDavCancelHandle? = null
    ): Summary = withCrossProcessSyncLock(context) {
        val appCtx = context.applicationContext ?: context
        val config = configOverride ?: loadConfig(appCtx)
        if (!config.isConfigured) {
            throw IOException("WebDAV is not configured")
        }
        createClient(config).use { client ->
            cancelHandle?.attach(client)
            try {
                val remoteRoot = config.normalizedRemotePath().trimStart('/')

                val localGames = LinkedHashMap<String, File>()
                for (root in AppStorage.saveRoots(appCtx)) {
                    val children = root.listFiles() ?: continue
                    for (child in children) {
                        if (!child.isDirectory || child.name.startsWith(".")) continue
                        if (!localGames.containsKey(child.name)) {
                            localGames[child.name] = AppStorage.saveDir(appCtx, child.name)
                        }
                    }
                }

                val remoteGames = LinkedHashSet<String>()
                if (mode == Mode.TWO_WAY && config.syncAllGames) {
                    val entries = client.listDirectory(remoteRoot)
                    if (entries != null) {
                        for (entry in entries) {
                            if (entry.isDirectory && isSafeSegment(entry.name) && !entry.name.startsWith(".")) {
                                remoteGames.add(entry.name)
                            }
                        }
                    }
                }

                val candidateNames = if (config.syncAllGames) {
                    (localGames.keys + remoteGames)
                } else {
                    config.selectedGames.filter { isSafeSegment(it) }
                }
                val allNames = candidateNames.toSortedSet(String.CASE_INSENSITIVE_ORDER).toList()
                val total = Summary()
                allNames.forEachIndexed { idx, name ->
                    if (isCancelled() || cancelHandle?.isCancelled == true) return@withCrossProcessSyncLock total
                    onProgress?.invoke(idx + 1, allNames.size, name)
                    val localDir = localGames[name] ?: AppStorage.saveDir(appCtx, name)
                    val gameSummary = syncGameInternal(
                        context = appCtx,
                        client = client,
                        config = config,
                        gameName = name,
                        localDir = localDir,
                        mode = mode,
                        isCancelled = { isCancelled() || cancelHandle?.isCancelled == true },
                        cancelHandle = cancelHandle
                    )
                    total.merge(gameSummary)
                }
                if (!isCancelled() && cancelHandle?.isCancelled != true) {
                    touchLastSyncTime(appCtx, config)
                }
                total
            } finally {
                cancelHandle?.detach(client)
            }
        }
    }

    @JvmOverloads
    fun listConflicts(
        context: Context,
        saveDir: File,
        configOverride: WebDavConfig? = null
    ): List<ConflictEntry> = withCrossProcessSyncLock(context) {
        val appCtx = context.applicationContext ?: context
        val config = configOverride ?: loadConfigSummary(appCtx)
        if (!config.isConfigured || !isSafeSegment(saveDir.name)) return@withCrossProcessSyncLock emptyList()
        val stateFile = stateFileFor(appCtx, config, saveDir.name)
        val records = loadRecords(stateFile)
        records.entries
            .asSequence()
            .filter { it.value.conflictHashes != null }
            .sortedBy { it.key }
            .mapNotNull { (relPath, rec) ->
                val localFile = safeLocalFile(saveDir, relPath) ?: return@mapNotNull null
                val conflictFile = findPrimaryConflictFile(saveDir, relPath, rec.conflictFile)
                ConflictEntry(
                    relativePath = relPath,
                    localFile = localFile,
                    conflictFile = conflictFile,
                    localHash = rec.conflictHashes?.getOrNull(0)?.takeIf { it.isNotEmpty() },
                    remoteHash = rec.conflictHashes?.getOrNull(1)?.takeIf { it.isNotEmpty() },
                    remoteSize = rec.remoteSize
                )
            }
            .toList()
    }

    @JvmOverloads
    @Throws(IOException::class)
    fun resolveConflictKeepLocal(
        context: Context,
        saveDir: File,
        relativePath: String,
        configOverride: WebDavConfig? = null,
        cancelHandle: WebDavCancelHandle? = null
    ) = withCrossProcessSyncLock(context) {
        val appCtx = context.applicationContext ?: context
        val config = configOverride ?: loadConfig(appCtx)
        if (!config.isConfigured) throw IOException("WebDAV is not configured")
        val gameName = saveDir.name
        if (!isSafeSegment(gameName)) throw IOException("Unsafe save directory name: $gameName")
        val localFile = safeLocalFile(saveDir, relativePath)
            ?: throw IOException("Unsafe relative path: $relativePath")
        if (!isNoSymlinkPath(saveDir, relativePath)) {
            throw IOException("Refusing to follow symbolic link: $relativePath")
        }
        if (!localFile.isFile) {
            throw IOException("Local save file not found: $relativePath")
        }
        val localBytes = readStableBytes(localFile)
            ?: throw IOException("Local save changed during conflict resolution: $relativePath")
        val localHash = sha256Hex(localBytes)

        val remoteRoot = config.normalizedRemotePath().trimStart('/')
        val remoteGamePath = if (remoteRoot.isEmpty()) gameName else "$remoteRoot/$gameName"
        val remoteFilePath = "$remoteGamePath/$relativePath"
        val parentRel = relativePath.substringBeforeLast('/', "")
        val remoteParentDir = if (parentRel.isEmpty()) remoteGamePath else "$remoteGamePath/$parentRel"

        createClient(config).use { client ->
            cancelHandle?.attach(client)
            try {
                if (cancelHandle?.isCancelled == true) throw IOException("WebDAV request cancelled")
                client.ensureDirectory(remoteParentDir)
                val (etag, lastMod) = client.upload(
                    remoteFilePath,
                    localBytes,
                    expectedEtag = null,
                    createOnly = false
                )
                val hasUploadMeta = !etag.isNullOrEmpty() || !lastMod.isNullOrEmpty()

                val stateFile = stateFileFor(appCtx, config, gameName)
                val records = loadRecords(stateFile)
                val previousConflictFile = records[relativePath]?.conflictFile
                records[relativePath] = FileRecord(
                    hash = localHash,
                    remoteEtag = etag,
                    remoteModified = lastMod,
                    remoteSize = if (hasUploadMeta) localBytes.size.toLong() else -1L,
                    conflictHashes = null,
                    conflictFile = null
                )
                saveRecords(stateFile, records)
                deleteConflictCopies(saveDir, relativePath, previousConflictFile)
                touchLastSyncTime(appCtx, config)
            } finally {
                cancelHandle?.detach(client)
            }
        }
    }

    @JvmOverloads
    @Throws(IOException::class)
    fun resolveConflictKeepCloud(
        context: Context,
        saveDir: File,
        relativePath: String,
        configOverride: WebDavConfig? = null,
        cancelHandle: WebDavCancelHandle? = null
    ) = withCrossProcessSyncLock(context) {
        val appCtx = context.applicationContext ?: context
        val config = configOverride ?: loadConfig(appCtx)
        if (!config.isConfigured) throw IOException("WebDAV is not configured")
        val gameName = saveDir.name
        if (!isSafeSegment(gameName)) throw IOException("Unsafe save directory name: $gameName")
        val targetFile = safeLocalFile(saveDir, relativePath)
            ?: throw IOException("Unsafe relative path: $relativePath")
        if (!isNoSymlinkPath(saveDir, relativePath)) {
            throw IOException("Refusing to follow symbolic link: $relativePath")
        }

        val stateFile = stateFileFor(appCtx, config, gameName)
        val records = loadRecords(stateFile)
        val base = records[relativePath]
        val hashBuffer = ByteArray(64 * 1024)
        val expectedLocalHash = if (targetFile.isFile) {
            readStableHash(targetFile, hashBuffer)
                ?: throw IOException("Local save changed during conflict resolution: $relativePath")
        } else {
            null
        }

        val remoteRoot = config.normalizedRemotePath().trimStart('/')
        val remoteGamePath = if (remoteRoot.isEmpty()) gameName else "$remoteRoot/$gameName"
        val remoteFilePath = "$remoteGamePath/$relativePath"
        val parentRel = relativePath.substringBeforeLast('/', "")
        val remoteParentDir = if (parentRel.isEmpty()) remoteGamePath else "$remoteGamePath/$parentRel"
        val leaf = relativePath.substringAfterLast('/')

        createClient(config).use { client ->
            cancelHandle?.attach(client)
            try {
                if (cancelHandle?.isCancelled == true) throw IOException("WebDAV request cancelled")
                val fresh = client.listDirectory(remoteParentDir)
                    ?.firstOrNull { !it.isDirectory && it.name == leaf }
                    ?: throw IOException("Remote save not found: $remoteFilePath")
                val remoteBytes = client.download(remoteFilePath, fresh)
                if (cancelHandle?.isCancelled == true) throw IOException("WebDAV request cancelled")
                val remoteHash = sha256Hex(remoteBytes)

                createAutoBackupOrThrow(appCtx, saveDir)

                val commit = {
                    writeAtomicBytes(targetFile, remoteBytes) {
                        val unchanged = if (expectedLocalHash == null) !targetFile.exists()
                            else readStableHash(targetFile, hashBuffer) == expectedLocalHash
                        if (!unchanged) {
                            throw IOException("Local save changed during conflict resolution: $targetFile")
                        }
                    }
                }
                val written = if (cancelHandle != null) {
                    cancelHandle.runWriteIfActive(commit)
                } else {
                    commit()
                    true
                }
                if (!written) throw IOException("WebDAV request cancelled")

                val previousConflictFile = base?.conflictFile
                records[relativePath] = FileRecord(
                    hash = remoteHash,
                    remoteEtag = fresh.etag,
                    remoteModified = fresh.lastModified,
                    remoteSize = remoteBytes.size.toLong(),
                    conflictHashes = null,
                    conflictFile = null
                )
                saveRecords(stateFile, records)
                deleteConflictCopies(saveDir, relativePath, previousConflictFile)
                touchLastSyncTime(appCtx, config)
            } finally {
                cancelHandle?.detach(client)
            }
        }
    }

    private fun createClient(config: WebDavConfig): RemoteSaveTransport =
        if (config.protocol == SyncProtocol.WEBDAV) {
            WebDavTransportAdapter(
                WebDavClient(
                    rawBaseUrl = config.serverUrl,
                    username = config.username,
                    password = config.password
                )
            )
        } else {
            NativeSyncTransport(config)
        }

    private fun syncGameInternal(
        context: Context,
        client: RemoteSaveTransport,
        config: WebDavConfig,
        gameName: String,
        localDir: File,
        mode: Mode,
        isCancelled: () -> Boolean,
        cancelHandle: WebDavCancelHandle? = null
    ): Summary {
        val summary = Summary()
        if (!isSafeSegment(gameName) || isCancelled()) return summary

        val remoteRoot = config.normalizedRemotePath().trimStart('/')
        val remoteGamePath = if (remoteRoot.isEmpty()) gameName else "$remoteRoot/$gameName"

        val localFiles = scanLocalFiles(localDir)
        val remoteFiles = scanRemoteFiles(client, remoteGamePath, isCancelled)
        if (isCancelled()) return summary
        if (localFiles.isEmpty() && remoteFiles.isEmpty()) return summary

        val stateFile = stateFileFor(context, config, gameName)
        val records = loadRecords(stateFile)
        var stateDirty = false
        var backedUp = false
        val ensuredRemoteDirs = HashSet<String>()

        fun ensureRemoteParent(relPath: String) {
            val parentRel = relPath.substringBeforeLast('/', "")
            val targetDir = if (parentRel.isEmpty()) remoteGamePath else "$remoteGamePath/$parentRel"
            if (ensuredRemoteDirs.add(targetDir)) {
                client.ensureDirectory(targetDir)
            }
        }

        // Reuse one buffer per game. A metadata match still needs a content check.
        val hashBuffer by lazy(LazyThreadSafetyMode.NONE) { ByteArray(64 * 1024) }

        fun guardedWrite(target: File, data: ByteArray, expectedHash: String? = null): Boolean {
            if (isCancelled()) return false
            val commit = {
                writeAtomicBytes(target, data) {
                    // The game can save while GET, backup or fsync is in progress.
                    val unchanged = if (expectedHash == null) !target.exists()
                        else readStableHash(target, hashBuffer) == expectedHash
                    if (!unchanged) throw IOException("Local save changed during WebDAV sync: $target")
                }
            }
            if (cancelHandle != null) return cancelHandle.runWriteIfActive(commit)
            commit()
            return true
        }

        fun recordConflict(
            relPath: String,
            base: FileRecord?,
            localHash: String,
            remoteBytes: ByteArray,
            remoteHash: String,
            etag: String?,
            lastMod: String?
        ) {
            if (mode == Mode.TWO_WAY) {
                val pair = listOf(localHash, remoteHash)
                if (base?.conflictHashes != pair) {
                    val conflictFile = uniqueConflictFile(localDir, relPath)
                    if (!guardedWrite(conflictFile, remoteBytes)) return
                    val parentRel = relPath.substringBeforeLast('/', "")
                    val conflictRel = if (parentRel.isEmpty()) conflictFile.name else "$parentRel/${conflictFile.name}"
                    records[relPath] = FileRecord(
                        hash = base?.hash.orEmpty(),
                        remoteEtag = etag,
                        remoteModified = lastMod,
                        remoteSize = remoteBytes.size.toLong(),
                        conflictHashes = pair,
                        conflictFile = conflictRel
                    )
                    stateDirty = true
                }
            }
            summary.conflicts++
        }

        fun uploadWithConflictCheck(
            relPath: String,
            localFile: File,
            base: FileRecord?,
            expectedEtag: String?,
            createOnly: Boolean
        ) {
            val localBytes = readStableBytes(localFile)
            if (localBytes == null) {
                summary.skipped++
                return
            }
            val localHash = sha256Hex(localBytes)
            ensureRemoteParent(relPath)
            try {
                val (etag, lastMod) = client.upload(
                    "$remoteGamePath/$relPath",
                    localBytes,
                    expectedEtag = expectedEtag,
                    createOnly = createOnly
                )
                records[relPath] = FileRecord(
                    hash = localHash,
                    remoteEtag = etag,
                    remoteModified = lastMod,
                    remoteSize = localBytes.size.toLong()
                )
                stateDirty = true
                summary.pushed++
            } catch (e: WebDavHttpException) {
                if (e.statusCode != 412) throw e
                // A failed conditional PUT invalidates the old listing. Validate
                // the conflict copy against a fresh size and ETag.
                val remotePath = "$remoteGamePath/$relPath"
                val fresh = client.listDirectory(remotePath.substringBeforeLast('/'))
                    ?.firstOrNull { !it.isDirectory && it.name == relPath.substringAfterLast('/') }
                    ?: throw IOException("Remote save disappeared after HTTP 412: $remotePath")
                val remoteBytes = client.download(remotePath, fresh)
                if (isCancelled()) return
                val remoteHash = sha256Hex(remoteBytes)
                if (remoteHash == localHash) {
                    records[relPath] = FileRecord(
                        hash = localHash,
                        remoteEtag = null,
                        remoteModified = null,
                        remoteSize = remoteBytes.size.toLong()
                    )
                    stateDirty = true
                } else {
                    recordConflict(relPath, base, localHash, remoteBytes, remoteHash, null, null)
                }
            }
        }

        // Return false when cancellation stops the batch.
        fun syncPath(relPath: String): Boolean {
            val localFile = localFiles[relPath]
            val remoteEntry = remoteFiles[relPath]
            if (mode == Mode.UPLOAD_ONLY && localFile == null) return true

            val base = records[relPath]
            if (localFile != null && remoteEntry != null) {
                val localHash = readStableHash(localFile, hashBuffer)
                if (localHash == null) {
                    summary.skipped++
                    return true
                }
                val localChanged = base == null || localHash != base.hash
                val remoteMetaUnchanged = base != null && remoteMetadataMatches(remoteEntry, base)

                if (!localChanged && remoteMetaUnchanged) {
                    return true
                }
                if (localChanged && remoteMetaUnchanged) {
                    uploadWithConflictCheck(
                        relPath = relPath,
                        localFile = localFile,
                        base = base,
                        expectedEtag = remoteEntry.etag,
                        createOnly = false
                    )
                    return true
                }

                // Remote may have changed (or first sync): download to compare exact content hash.
                val remoteBytes = client.download("$remoteGamePath/$relPath", remoteEntry)
                if (isCancelled()) return false
                val remoteHash = sha256Hex(remoteBytes)
                if (remoteHash == localHash) {
                    records[relPath] = FileRecord(
                        hash = localHash,
                        remoteEtag = remoteEntry.etag,
                        remoteModified = remoteEntry.lastModified,
                        remoteSize = remoteBytes.size.toLong()
                    )
                    stateDirty = true
                    return true
                }

                val remoteChanged = base == null || remoteHash != base.hash
                if (localChanged && remoteChanged) {
                    recordConflict(
                        relPath, base, localHash, remoteBytes, remoteHash,
                        remoteEntry.etag, remoteEntry.lastModified
                    )
                    return true
                }

                if (remoteChanged) {
                    if (mode != Mode.TWO_WAY || isCancelled()) return true
                    if (!backedUp) {
                        createAutoBackupOrThrow(context, localDir)
                        backedUp = true
                    }
                    val target = safeLocalFile(localDir, relPath) ?: return true
                    if (!guardedWrite(target, remoteBytes, localHash)) return false
                    records[relPath] = FileRecord(
                        hash = remoteHash,
                        remoteEtag = remoteEntry.etag,
                        remoteModified = remoteEntry.lastModified,
                        remoteSize = remoteBytes.size.toLong()
                    )
                    stateDirty = true
                    summary.pulled++
                } else if (localChanged) {
                    uploadWithConflictCheck(
                        relPath = relPath,
                        localFile = localFile,
                        base = base,
                        expectedEtag = remoteEntry.etag,
                        createOnly = false
                    )
                }
            } else if (localFile != null) {
                uploadWithConflictCheck(
                    relPath = relPath,
                    localFile = localFile,
                    base = base,
                    expectedEtag = null,
                    createOnly = true
                )
            } else if (remoteEntry != null && mode == Mode.TWO_WAY) {
                val target = safeLocalFile(localDir, relPath) ?: return true
                val remoteBytes = client.download("$remoteGamePath/$relPath", remoteEntry)
                if (isCancelled()) return false
                val remoteHash = sha256Hex(remoteBytes)
                if (!guardedWrite(target, remoteBytes)) return false
                records[relPath] = FileRecord(
                    hash = remoteHash,
                    remoteEtag = remoteEntry.etag,
                    remoteModified = remoteEntry.lastModified,
                    remoteSize = remoteBytes.size.toLong()
                )
                stateDirty = true
                summary.pulled++
            }
            return true
        }

        // Keep already committed files (especially conflict copies) on record
        // if a later path fails, without hiding either I/O error.
        try {
            for (relPath in (localFiles.keys + remoteFiles.keys).sorted()) {
                if (isCancelled() || !syncPath(relPath)) break
            }
        } catch (failure: Exception) {
            if (stateDirty) {
                try {
                    saveRecords(stateFile, records)
                } catch (saveFailure: Exception) {
                    failure.addSuppressed(saveFailure)
                }
            }
            throw failure
        }
        if (stateDirty) saveRecords(stateFile, records)
        return summary
    }

    private fun remoteMetadataMatches(entry: WebDavEntry, record: FileRecord): Boolean {
        if (record.conflictHashes != null) return false
        // Older clients could associate a short response with the full file's ETag.
        if (entry.size >= 0L && record.remoteSize >= 0L && entry.size != record.remoteSize) return false
        if (!entry.etag.isNullOrEmpty() && !record.remoteEtag.isNullOrEmpty()) {
            return entry.etag == record.remoteEtag
        }
        if (!entry.lastModified.isNullOrEmpty() && !record.remoteModified.isNullOrEmpty() &&
            entry.size >= 0L && record.remoteSize >= 0L
        ) {
            return entry.lastModified == record.remoteModified && entry.size == record.remoteSize
        }
        return false
    }

    private fun scanLocalFiles(root: File): Map<String, File> {
        if (!root.isDirectory) return emptyMap()
        val result = LinkedHashMap<String, File>()
        fun visit(dir: File, prefix: String, depth: Int) {
            if (depth > MAX_SCAN_DEPTH) return
            val children = dir.listFiles() ?: return
            for (child in children) {
                val name = child.name
                if (shouldIgnoreEntry(name)) continue
                try {
                    if (Files.isSymbolicLink(child.toPath())) continue
                } catch (_: Throwable) {
                }
                val rel = if (prefix.isEmpty()) name else "$prefix/$name"
                if (child.isDirectory) {
                    visit(child, rel, depth + 1)
                } else if (child.isFile) {
                    result[rel] = child
                }
            }
        }
        visit(root, "", 0)
        return result
    }

    private fun scanRemoteFiles(
        client: RemoteSaveTransport,
        remoteGamePath: String,
        isCancelled: () -> Boolean
    ): Map<String, WebDavEntry> {
        val result = LinkedHashMap<String, WebDavEntry>()
        fun visit(remoteDir: String, relPrefix: String, depth: Int) {
            if (depth > MAX_SCAN_DEPTH || isCancelled()) return
            val entries = client.listDirectory(remoteDir, relPrefix) ?: return
            for (entry in entries) {
                if (isCancelled()) return
                if (!isSafeSegment(entry.name) || shouldIgnoreEntry(entry.name)) continue
                if (entry.isDirectory) {
                    visit("$remoteDir/${entry.name}", entry.relativePath, depth + 1)
                } else {
                    result[entry.relativePath] = entry
                }
            }
        }
        visit(remoteGamePath, "", 0)
        return result
    }

    internal fun shouldIgnoreEntry(name: String): Boolean {
        if (name.isEmpty() || name.startsWith(".")) return true
        val lower = name.lowercase(Locale.ROOT)
        if (SaveBackupRestore.isDiagnosticLogFile(lower)) return true
        if (lower.endsWith(".hub-edit.bak") || lower.endsWith(".tmp") || lower.endsWith(".part")) return true
        if (lower.contains(".conflict-")) return true
        return false
    }

    internal fun isSafeSegment(name: String): Boolean =
        name.isNotEmpty() && name != "." && name != ".." && !name.contains('/') && !name.contains('\\')

    private fun safeLocalFile(root: File, relPath: String): File? {
        val parts = relPath.split('/')
        if (parts.any { !isSafeSegment(it) }) return null
        val rootCanonical = root.canonicalFile
        val target = File(rootCanonical, relPath).canonicalFile
        if (!target.path.startsWith(rootCanonical.path + File.separator)) return null
        return target
    }

    private fun isNoSymlinkPath(root: File, relPath: String): Boolean {
        val parts = relPath.split('/')
        if (parts.any { !isSafeSegment(it) }) return false
        try {
            if (Files.isSymbolicLink(root.toPath())) return false
            var current = root
            for (part in parts) {
                current = File(current, part)
                if (Files.isSymbolicLink(current.toPath())) return false
            }
            return true
        } catch (_: Throwable) {
            return false
        }
    }

    private fun isConflictCopyNameFor(candidateName: String, originalLeaf: String): Boolean {
        val dot = originalLeaf.lastIndexOf('.')
        val stem = if (dot > 0) originalLeaf.substring(0, dot) else originalLeaf
        val ext = if (dot > 0) originalLeaf.substring(dot) else ""
        val prefix = "$stem.conflict-"
        if (!candidateName.startsWith(prefix)) return false
        if (ext.isNotEmpty() && !candidateName.endsWith(ext)) return false
        if (candidateName.length <= prefix.length + ext.length) return false
        val middle = candidateName.substring(prefix.length, candidateName.length - ext.length)
        return CONFLICT_STAMP_REGEX.matches(middle)
    }

    private fun findConflictCopies(root: File, relPath: String, recordedConflictRel: String?): List<File> {
        val out = LinkedHashMap<String, File>()
        fun addIfSafe(file: File, candidateRel: String) {
            if (!isNoSymlinkPath(root, candidateRel)) return
            val canonical = try {
                file.canonicalFile
            } catch (_: Throwable) {
                return
            }
            val rootCanonical = try {
                root.canonicalFile
            } catch (_: Throwable) {
                return
            }
            if (!canonical.path.startsWith(rootCanonical.path + File.separator)) return
            if (canonical.isFile && !Files.isSymbolicLink(canonical.toPath())) {
                out.putIfAbsent(canonical.path, canonical)
            }
        }
        if (!recordedConflictRel.isNullOrEmpty()) {
            safeLocalFile(root, recordedConflictRel)?.let { addIfSafe(it, recordedConflictRel) }
        }
        val target = safeLocalFile(root, relPath) ?: return out.values.toList()
        val parentRel = relPath.substringBeforeLast('/', "")
        val leaf = relPath.substringAfterLast('/')
        val parentDir = target.parentFile
        if (parentDir != null && parentDir.isDirectory) {
            val discovered = parentDir.listFiles()
                ?.filter { child ->
                    child.isFile &&
                        isSafeSegment(child.name) &&
                        isConflictCopyNameFor(child.name, leaf) &&
                        !runCatching { Files.isSymbolicLink(child.toPath()) }.getOrDefault(true)
                }
                ?.sortedWith(compareByDescending<File> { it.lastModified() }.thenByDescending { it.name })
                .orEmpty()
            for (child in discovered) {
                val childRel = if (parentRel.isEmpty()) child.name else "$parentRel/${child.name}"
                addIfSafe(child, childRel)
            }
        }
        return out.values.toList()
    }

    private fun findPrimaryConflictFile(root: File, relPath: String, recordedConflictRel: String?): File? =
        findConflictCopies(root, relPath, recordedConflictRel).firstOrNull()

    private fun deleteConflictCopies(root: File, relPath: String, recordedConflictRel: String?) {
        for (copy in findConflictCopies(root, relPath, recordedConflictRel)) {
            runCatching { copy.delete() }
        }
    }

    private fun uniqueConflictFile(root: File, relPath: String): File {
        val parentRel = relPath.substringBeforeLast('/', "")
        val leaf = relPath.substringAfterLast('/')
        val dot = leaf.lastIndexOf('.')
        val stem = if (dot > 0) leaf.substring(0, dot) else leaf
        val ext = if (dot > 0) leaf.substring(dot) else ""
        val stamp = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(Date())
        val parentDir = if (parentRel.isEmpty()) root else File(root, parentRel)
        var candidate = File(parentDir, "$stem.conflict-$stamp$ext")
        var idx = 2
        while (candidate.exists()) {
            candidate = File(parentDir, "$stem.conflict-$stamp-$idx$ext")
            idx++
        }
        return candidate
    }

    private fun readStableHash(file: File, buffer: ByteArray): String? {
        return try {
            val length = file.length()
            val modified = file.lastModified()
            val digest = MessageDigest.getInstance("SHA-256")
            var total = 0L
            file.inputStream().use { input ->
                while (true) {
                    val size = input.read(buffer)
                    if (size < 0) break
                    digest.update(buffer, 0, size)
                    total += size
                }
            }
            if (total == length && file.length() == length && file.lastModified() == modified) {
                digest.digest().digestHex()
            } else null
        } catch (_: IOException) {
            null
        } catch (_: SecurityException) {
            null
        }
    }

    private fun readStableBytes(file: File): ByteArray? {
        return try {
            val lenBefore = file.length()
            val modBefore = file.lastModified()
            val bytes = file.readBytes()
            if (bytes.size.toLong() == lenBefore && file.lastModified() == modBefore) bytes else null
        } catch (_: Throwable) {
            null
        }
    }

    private fun createAutoBackupOrThrow(context: Context, localDir: File) {
        if (!localDir.isDirectory) return
        val files = scanLocalFiles(localDir)
        if (files.isEmpty()) return
        val backup = SaveManagerActivity.backupSavesInDir(context, localDir, localDir.name)
        if (backup == null || !backup.isFile || backup.length() <= 0L) {
            throw IOException("Failed to create local save backup before WebDAV overwrite")
        }
    }

    private fun writeAtomicBytes(target: File, data: ByteArray, beforeCommit: () -> Unit = {}) {
        val parent = target.parentFile
        if (parent != null && !parent.isDirectory && !parent.mkdirs()) {
            throw IOException("Cannot create directory: $parent")
        }
        val tmp = File(parent, ".${target.name}.${UUID.randomUUID()}.tmp")
        try {
            FileOutputStream(tmp).use { fos ->
                fos.write(data)
                fos.flush()
                fos.fd.sync()
            }
            beforeCommit()
            // Android uses POSIX rename for same-directory replacement. A failure
            // must leave the previous save (or a colliding directory) intact.
            if (!tmp.renameTo(target)) {
                throw IOException("Cannot commit file: $target")
            }
        } catch (t: Throwable) {
            tmp.delete()
            throw t
        }
    }

    private fun loadRecords(stateFile: File): MutableMap<String, FileRecord> {
        val out = LinkedHashMap<String, FileRecord>()
        if (!stateFile.isFile) return out
        try {
            val root = JSONObject(stateFile.readText(StandardCharsets.UTF_8))
            val filesObj = root.optJSONObject("files") ?: return out
            val keys = filesObj.keys()
            while (keys.hasNext()) {
                val path = keys.next()
                val obj = filesObj.optJSONObject(path) ?: continue
                val conflictArr = obj.optJSONArray("conflict")
                val conflicts = if (conflictArr != null && conflictArr.length() == 2) {
                    listOf(conflictArr.optString(0), conflictArr.optString(1))
                } else {
                    null
                }
                out[path] = FileRecord(
                    hash = obj.optString("hash", ""),
                    remoteEtag = obj.optString("etag", "").takeIf { it.isNotEmpty() },
                    remoteModified = obj.optString("lastModified", "").takeIf { it.isNotEmpty() },
                    remoteSize = obj.optLong("size", -1L),
                    conflictHashes = conflicts,
                    conflictFile = obj.optString("conflictFile", "").takeIf { it.isNotEmpty() }
                )
            }
        } catch (_: Throwable) {
        }
        return out
    }

    private fun saveRecords(stateFile: File, records: Map<String, FileRecord>) {
        val filesObj = JSONObject()
        for ((path, rec) in records) {
            val obj = JSONObject().apply {
                put("hash", rec.hash)
                if (!rec.remoteEtag.isNullOrEmpty()) put("etag", rec.remoteEtag)
                if (!rec.remoteModified.isNullOrEmpty()) put("lastModified", rec.remoteModified)
                if (rec.remoteSize >= 0L) put("size", rec.remoteSize)
                if (rec.conflictHashes != null) {
                    put("conflict", JSONArray(rec.conflictHashes))
                }
                if (!rec.conflictFile.isNullOrEmpty()) {
                    put("conflictFile", rec.conflictFile)
                }
            }
            filesObj.put(path, obj)
        }
        val root = JSONObject().put("files", filesObj)
        writeAtomicBytes(stateFile, root.toString().toByteArray(StandardCharsets.UTF_8))
    }

    private fun touchLastSyncTime(context: Context, config: WebDavConfig) {
        try {
            val stored = loadConfig(context)
            if (stored.protocol == config.protocol &&
                stored.serverUrl == config.normalizedServerUrl() &&
                stored.username == config.username.trim()
            ) {
                saveConfig(context, stored.copy(lastSyncTimeMs = System.currentTimeMillis()))
            }
        } catch (_: Throwable) {
        }
    }

    private fun configFile(context: Context): File = File(context.filesDir, CONFIG_FILE_NAME)
    private fun pendingUploadFile(context: Context): File = File(context.filesDir, PENDING_UPLOAD_FILE)

    private fun stateFileFor(context: Context, config: WebDavConfig, gameName: String): File {
        val gameHash = sha256Hex(gameName.toByteArray(StandardCharsets.UTF_8)).take(24)
        return File(File(File(context.filesDir, STATE_DIR_NAME), config.serverFingerprint()), "$gameHash.json")
    }

    private fun getOrCreateSecretKey(): SecretKey? {
        return try {
            val ks = KeyStore.getInstance("AndroidKeyStore")
            ks.load(null)
            (ks.getKey(KEYSTORE_ALIAS, null) as? SecretKey) ?: run {
                val kg = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore")
                kg.init(
                    KeyGenParameterSpec.Builder(
                        KEYSTORE_ALIAS,
                        KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT
                    )
                        .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                        .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                        .setKeySize(256)
                        .build()
                )
                kg.generateKey()
            }
        } catch (_: Throwable) {
            null
        }
    }

    private fun encryptPassword(plain: String): String {
        if (plain.isEmpty()) return ""
        val key = getOrCreateSecretKey()
        if (key != null) {
            try {
                val cipher = Cipher.getInstance("AES/GCM/NoPadding")
                cipher.init(Cipher.ENCRYPT_MODE, key)
                val iv = cipher.iv
                val ct = cipher.doFinal(plain.toByteArray(StandardCharsets.UTF_8))
                val combined = ByteArray(1 + iv.size + ct.size)
                combined[0] = iv.size.toByte()
                System.arraycopy(iv, 0, combined, 1, iv.size)
                System.arraycopy(ct, 0, combined, 1 + iv.size, ct.size)
                return "ks:" + Base64.getEncoder().encodeToString(combined)
            } catch (_: Throwable) {
            }
        }
        return "b64:" + Base64.getEncoder().encodeToString(plain.toByteArray(StandardCharsets.UTF_8))
    }

    private fun decryptPassword(encoded: String): String {
        if (encoded.isEmpty()) return ""
        return try {
            when {
                encoded.startsWith("ks:") -> {
                    val key = getOrCreateSecretKey() ?: return ""
                    val raw = Base64.getDecoder().decode(encoded.substring(3))
                    if (raw.size < 2) return ""
                    val ivLen = raw[0].toInt() and 0xFF
                    if (raw.size <= 1 + ivLen) return ""
                    val iv = raw.copyOfRange(1, 1 + ivLen)
                    val ct = raw.copyOfRange(1 + ivLen, raw.size)
                    val cipher = Cipher.getInstance("AES/GCM/NoPadding")
                    cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(128, iv))
                    String(cipher.doFinal(ct), StandardCharsets.UTF_8)
                }
                encoded.startsWith("b64:") -> {
                    String(Base64.getDecoder().decode(encoded.substring(4)), StandardCharsets.UTF_8)
                }
                else -> encoded
            }
        } catch (_: Throwable) {
            ""
        }
    }
}
