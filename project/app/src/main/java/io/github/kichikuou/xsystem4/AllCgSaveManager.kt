package io.github.kichikuou.xsystem4

import android.content.Context
import org.json.JSONException
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URLEncoder
import java.nio.file.Files
import java.security.MessageDigest
import java.util.Locale
import java.util.zip.ZipInputStream

data class AllCgSavePack(
    val gameId: String,
    val engine: String,
    val key: String,
    val size: Long,
    val sha256: String,
    val fileCount: Int,
    val files: List<String>,
    val source: String
)

data class AllCgSaveManifest(
    val version: Int,
    val updatedAt: String,
    val count: Int,
    val totalBytes: Long,
    val packs: List<AllCgSavePack>
) {
    fun findPack(gameId: String?): AllCgSavePack? {
        val slug = AllCgSaveManager.canonicalSlug(gameId) ?: return null
        return packs.firstOrNull { AllCgSaveManager.canonicalSlug(it.gameId) == slug }
    }
}

object AllCgSaveManager {
    const val CDN_BASE_URL = "https://alicehub.000.moe/allcgsaves"
    const val MANIFEST_URL = "$CDN_BASE_URL/manifest.json"
    const val FILES_BASE_URL = "$CDN_BASE_URL/files"
    const val MANIFEST_CACHE_FILE_NAME = "allcgsaves_manifest.json"

    const val MANIFEST_TTL_MS = 5L * 60L * 1000L
    const val MAX_MANIFEST_BYTES = 2 * 1024 * 1024
    const val MAX_PACK_BYTES = 64L * 1024L * 1024L
    const val MAX_EXTRACTED_FILES = 256
    const val MAX_EXTRACTED_BYTES = 128L * 1024L * 1024L

    private const val CONNECT_READ_TIMEOUT_MS = 15_000
    private const val DOWNLOAD_READ_TIMEOUT_MS = 30_000
    private const val HTTP_MAX_ATTEMPTS = 3

    private val SHA256_REGEX = Regex("^[0-9a-f]{64}$")
    private val GAME_ID_REGEX = Regex("^[a-zA-Z0-9_-]+$")

    private val cacheLock = Any()
    private var cachedManifest: AllCgSaveManifest? = null
    private var cachedManifestAtMs: Long = 0L

    @Volatile
    private var manifestFetcherOverride: ((String) -> String)? = null

    @Volatile
    private var packStreamOpenerOverride: ((String) -> InputStream)? = null

    @Volatile
    private var clockMs: () -> Long = { System.currentTimeMillis() }

    private class NonRetryableException(message: String, cause: Throwable? = null) : IOException(message, cause)

    private fun isRetryableHttpStatus(code: Int): Boolean =
        code == 408 || code == 429 || code in 500..599

    @JvmName("setManifestFetcherOverride")
    internal fun setManifestFetcherOverride(override: ((String) -> String)?) {
        manifestFetcherOverride = override
    }

    @JvmName("setPackStreamOpenerOverride")
    internal fun setPackStreamOpenerOverride(override: ((String) -> InputStream)?) {
        packStreamOpenerOverride = override
    }

    @JvmName("setClockMs")
    internal fun setClockMs(override: () -> Long) {
        clockMs = override
    }

    @JvmName("resetForTest")
    internal fun resetForTest() {
        synchronized(cacheLock) {
            cachedManifest = null
            cachedManifestAtMs = 0L
        }
        manifestFetcherOverride = null
        packStreamOpenerOverride = null
        clockMs = { System.currentTimeMillis() }
    }

    fun canonicalSlug(gameId: String?): String? {
        val normalized = gameId?.trim()?.lowercase(Locale.ROOT)?.takeIf { it.isNotEmpty() } ?: return null
        return when (normalized) {
            GameCatalog.ID_ESCALAYER_REBOOT -> "escalayerreboot"
            else -> normalized
        }
    }

    fun isSafeKey(key: String): Boolean {
        if (key.isEmpty() || key.startsWith(".") || key.contains("..") ||
            key.contains('/') || key.contains('\\') || key.contains(':') ||
            key.any { it.code < 0x20 }
        ) {
            return false
        }
        return true
    }

    fun isSafeGameId(gameId: String): Boolean =
        gameId.isNotEmpty() && GAME_ID_REGEX.matches(gameId)

    @JvmOverloads
    @Throws(IOException::class)
    fun packDownloadUrl(pack: AllCgSavePack, baseUrl: String = CDN_BASE_URL): String {
        if (!isSafeKey(pack.key)) {
            throw IOException("Unsafe all-CG save pack key: ${pack.key}")
        }
        val encodedKey = URLEncoder.encode(pack.key, "UTF-8").replace("+", "%20")
        return "${baseUrl.trimEnd('/')}/files/$encodedKey"
    }

    private fun JSONObject.optNonNullString(name: String): String =
        if (isNull(name)) "" else optString(name, "").trim()

    @Throws(IOException::class)
    fun parseManifest(json: String): AllCgSaveManifest {
        if (json.length > MAX_MANIFEST_BYTES || json.toByteArray(Charsets.UTF_8).size > MAX_MANIFEST_BYTES) {
            throw IOException("All-CG save manifest too large")
        }
        val root = try {
            JSONObject(json)
        } catch (e: JSONException) {
            throw IOException("Invalid all-CG save manifest JSON", e)
        }
        val version = root.optInt("version", 0)
        if (version < 1) {
            throw IOException("Unsupported all-CG save manifest version: $version")
        }
        val packsArray = root.optJSONArray("packs")
            ?: throw IOException("Missing packs array in all-CG save manifest")
        val updatedAt = root.optNonNullString("updatedAt")

        val packs = ArrayList<AllCgSavePack>(packsArray.length())
        for (i in 0 until packsArray.length()) {
            val obj = packsArray.optJSONObject(i)
                ?: throw IOException("Invalid pack entry at index $i")
            val rawGameId = obj.optNonNullString("gameId")
            if (!isSafeGameId(rawGameId)) {
                throw IOException("Invalid gameId in all-CG save manifest: $rawGameId")
            }
            val normalizedGameId = canonicalSlug(rawGameId)
                ?: throw IOException("Blank gameId in all-CG save manifest")
            val key = obj.optNonNullString("key")
            if (!isSafeKey(key)) {
                throw IOException("Unsafe key in all-CG save manifest: $key")
            }
            val rawSize = obj.opt("size")
            val size = if (rawSize is Number) rawSize.toLong() else -1L
            if (size <= 0L || size > MAX_PACK_BYTES) {
                throw IOException("Invalid size for $normalizedGameId: $size")
            }
            val sha256 = obj.optNonNullString("sha256").lowercase(Locale.ROOT)
            if (!SHA256_REGEX.matches(sha256)) {
                throw IOException("Invalid sha256 for $normalizedGameId")
            }
            val engine = obj.optNonNullString("engine")
            val source = obj.optNonNullString("source")
            val files = mutableListOf<String>()
            val filesArray = obj.optJSONArray("files")
            if (filesArray != null) {
                for (j in 0 until filesArray.length()) {
                    if (!filesArray.isNull(j)) {
                        val name = filesArray.optString(j, "").trim()
                        if (name.isNotEmpty()) {
                            files.add(name)
                        }
                    }
                }
            }
            val rawFileCount = obj.optInt("fileCount", files.size)
            val fileCount = if (rawFileCount > 0) rawFileCount else files.size

            packs.add(
                AllCgSavePack(
                    gameId = normalizedGameId,
                    engine = engine,
                    key = key,
                    size = size,
                    sha256 = sha256,
                    fileCount = fileCount,
                    files = files,
                    source = source
                )
            )
        }

        val count = root.optInt("count", packs.size).let { if (it >= 0) it else packs.size }
        val totalBytes = root.optLong("totalBytes", packs.sumOf { it.size })
        return AllCgSaveManifest(
            version = version,
            updatedAt = updatedAt,
            count = count,
            totalBytes = totalBytes,
            packs = packs
        )
    }

    @JvmOverloads
    @Throws(IOException::class)
    fun fetchManifest(context: Context, forceRefresh: Boolean = false): AllCgSaveManifest {
        if (!AppSettings.isOnlineInstallEnabled(context)) {
            throw IOException("Online features are disabled")
        }
        val now = clockMs()
        if (!forceRefresh) {
            synchronized(cacheLock) {
                val cached = cachedManifest
                if (cached != null && now >= cachedManifestAtMs && (now - cachedManifestAtMs) < MANIFEST_TTL_MS) {
                    return cached
                }
            }
        }

        val cacheFile = File(context.cacheDir, MANIFEST_CACHE_FILE_NAME)
        return try {
            val fetcher = manifestFetcherOverride ?: ::fetchManifestJsonFromHttp
            val rawJson = fetcher(MANIFEST_URL)
            val manifest = parseManifest(rawJson)
            writeDiskCacheAtomically(cacheFile, rawJson)
            synchronized(cacheLock) {
                cachedManifest = manifest
                cachedManifestAtMs = clockMs()
            }
            manifest
        } catch (networkErr: IOException) {
            val fallback = readDiskCacheOrNull(cacheFile)
            if (fallback != null) {
                fallback
            } else {
                throw networkErr
            }
        }
    }

    private fun readDiskCacheOrNull(cacheFile: File): AllCgSaveManifest? {
        if (!cacheFile.isFile) return null
        val len = cacheFile.length()
        if (len <= 0L || len > MAX_MANIFEST_BYTES) return null
        return try {
            parseManifest(cacheFile.readText(Charsets.UTF_8))
        } catch (_: Throwable) {
            null
        }
    }

    private fun writeDiskCacheAtomically(cacheFile: File, rawJson: String) {
        try {
            val parent = cacheFile.parentFile ?: return
            if (!parent.isDirectory && !parent.mkdirs()) return
            val tmp = File(parent, ".${cacheFile.name}.${System.nanoTime()}.tmp")
            try {
                tmp.writeText(rawJson, Charsets.UTF_8)
                if (!tmp.renameTo(cacheFile)) {
                    tmp.copyTo(cacheFile, overwrite = true)
                    tmp.delete()
                }
            } finally {
                if (tmp.exists()) tmp.delete()
            }
        } catch (_: Throwable) {
            // Disk cache failure must not fail a valid manifest fetch.
        }
    }

    @Throws(IOException::class)
    private fun fetchManifestJsonFromHttp(url: String): String {
        var lastErr: IOException? = null
        for (attempt in 0 until HTTP_MAX_ATTEMPTS) {
            var conn: HttpURLConnection? = null
            try {
                conn = OnlineInstaller.openFollowingRedirects(
                    initialUrl = url,
                    headers = mapOf(
                        "User-Agent" to OnlineInstaller.DEFAULT_USER_AGENT,
                        "Accept" to "application/json",
                        "Accept-Encoding" to "identity"
                    ),
                    readTimeoutMs = CONNECT_READ_TIMEOUT_MS
                )
                val code = conn.responseCode
                if (code != HttpURLConnection.HTTP_OK) {
                    if (isRetryableHttpStatus(code)) {
                        throw IOException("HTTP $code")
                    }
                    throw NonRetryableException("HTTP $code")
                }
                return conn.inputStream.use { input ->
                    val buf = ByteArray(8192)
                    val out = ByteArrayOutputStream()
                    while (true) {
                        val n = input.read(buf)
                        if (n < 0) break
                        if (out.size() + n > MAX_MANIFEST_BYTES) {
                            throw NonRetryableException("All-CG save manifest too large")
                        }
                        out.write(buf, 0, n)
                    }
                    out.toString(Charsets.UTF_8.name())
                }
            } catch (e: NonRetryableException) {
                throw e
            } catch (e: IOException) {
                lastErr = e
                if (attempt < HTTP_MAX_ATTEMPTS - 1) {
                    try {
                        Thread.sleep(500L * (attempt + 1))
                    } catch (_: InterruptedException) {
                        Thread.currentThread().interrupt()
                        throw e
                    }
                }
            } finally {
                try {
                    conn?.disconnect()
                } catch (_: Throwable) {
                }
            }
        }
        throw lastErr ?: IOException("Failed to fetch all-CG save manifest")
    }

    @Throws(IOException::class)
    fun verifyZipFile(zipFile: File, expectedSize: Long, expectedSha256: String) {
        if (expectedSize <= 0L || expectedSize > MAX_PACK_BYTES) {
            throw IOException("Invalid expected pack size: $expectedSize")
        }
        val normalizedExpected = expectedSha256.trim().lowercase(Locale.ROOT)
        if (!SHA256_REGEX.matches(normalizedExpected)) {
            throw IOException("Invalid expected SHA-256")
        }
        if (!zipFile.isFile) {
            throw IOException("Pack archive does not exist: ${zipFile.name}")
        }
        val md = MessageDigest.getInstance("SHA-256")
        var bytesRead = 0L
        FileInputStream(zipFile).buffered().use { input ->
            val buf = ByteArray(16 * 1024)
            while (true) {
                val n = input.read(buf)
                if (n < 0) break
                if (n == 0) continue
                bytesRead += n.toLong()
                if (bytesRead > MAX_PACK_BYTES || bytesRead > expectedSize) {
                    throw IOException("Pack size exceeds expected limit: expected $expectedSize, got >$bytesRead")
                }
                md.update(buf, 0, n)
            }
        }
        if (bytesRead != expectedSize) {
            throw IOException("Pack size mismatch: expected $expectedSize, got $bytesRead")
        }
        val actualSha256 = md.digest().toLowerHex()
        if (actualSha256 != normalizedExpected) {
            throw IOException("Pack SHA-256 mismatch: expected $normalizedExpected, got $actualSha256")
        }
    }

    @Throws(IOException::class)
    fun downloadAndVerifyPack(pack: AllCgSavePack, destZip: File) {
        val overrideOpener = packStreamOpenerOverride
        if (overrideOpener != null) {
            downloadAndVerifyPackWithStream(pack, destZip, overrideOpener)
            return
        }
        downloadAndVerifyPackFromHttp(pack, destZip)
    }

    @JvmName("downloadAndVerifyPackWithStream")
    @Throws(IOException::class)
    internal fun downloadAndVerifyPackWithStream(
        pack: AllCgSavePack,
        destZip: File,
        openStream: (String) -> InputStream
    ) {
        validatePackForDownload(pack)
        val url = packDownloadUrl(pack)
        val parent = destZip.absoluteFile.parentFile
            ?: throw IOException("Destination ZIP has no parent directory")
        if (!parent.isDirectory && !parent.mkdirs()) {
            throw IOException("Cannot create destination directory: $parent")
        }
        val tmpFile = File(parent, ".${destZip.name}.${System.nanoTime()}.tmp")
        try {
            openStream(url).use { input ->
                streamAndVerifyToFile(input, tmpFile, pack.size, pack.sha256, pack.key)
            }
            moveVerifiedTempIntoPlace(tmpFile, destZip, pack.size)
        } catch (t: Throwable) {
            tmpFile.delete()
            throw t
        } finally {
            if (tmpFile.exists()) {
                tmpFile.delete()
            }
        }
    }

    @Throws(IOException::class)
    private fun downloadAndVerifyPackFromHttp(pack: AllCgSavePack, destZip: File) {
        validatePackForDownload(pack)
        val url = packDownloadUrl(pack)
        val parent = destZip.absoluteFile.parentFile
            ?: throw IOException("Destination ZIP has no parent directory")
        if (!parent.isDirectory && !parent.mkdirs()) {
            throw IOException("Cannot create destination directory: $parent")
        }

        var lastErr: IOException? = null
        for (attempt in 0 until HTTP_MAX_ATTEMPTS) {
            var conn: HttpURLConnection? = null
            val tmpFile = File(parent, ".${destZip.name}.${System.nanoTime()}.tmp")
            try {
                conn = OnlineInstaller.openFollowingRedirects(
                    initialUrl = url,
                    headers = mapOf(
                        "User-Agent" to OnlineInstaller.DEFAULT_USER_AGENT,
                        "Accept-Encoding" to "identity"
                    ),
                    readTimeoutMs = DOWNLOAD_READ_TIMEOUT_MS
                )
                val code = conn.responseCode
                if (code != HttpURLConnection.HTTP_OK) {
                    if (isRetryableHttpStatus(code)) {
                        throw IOException("HTTP $code")
                    }
                    throw NonRetryableException("HTTP $code")
                }
                val contentLength = conn.contentLengthLong
                if (contentLength > MAX_PACK_BYTES) {
                    throw NonRetryableException("Pack exceeds 64 MiB download cap: $contentLength")
                }
                conn.inputStream.use { input ->
                    streamAndVerifyToFile(input, tmpFile, pack.size, pack.sha256, pack.key)
                }
                moveVerifiedTempIntoPlace(tmpFile, destZip, pack.size)
                return
            } catch (e: NonRetryableException) {
                tmpFile.delete()
                throw e
            } catch (e: IOException) {
                tmpFile.delete()
                lastErr = e
                if (attempt < HTTP_MAX_ATTEMPTS - 1) {
                    try {
                        Thread.sleep(600L * (attempt + 1))
                    } catch (_: InterruptedException) {
                        Thread.currentThread().interrupt()
                        throw e
                    }
                }
            } finally {
                if (tmpFile.exists()) tmpFile.delete()
                try {
                    conn?.disconnect()
                } catch (_: Throwable) {
                }
            }
        }
        throw lastErr ?: IOException("Failed to download all-CG save pack")
    }

    @Throws(IOException::class)
    private fun validatePackForDownload(pack: AllCgSavePack) {
        if (!isSafeKey(pack.key)) {
            throw NonRetryableException("Unsafe pack key: ${pack.key}")
        }
        if (pack.size <= 0L || pack.size > MAX_PACK_BYTES) {
            throw NonRetryableException("Invalid pack size: ${pack.size}")
        }
        if (!SHA256_REGEX.matches(pack.sha256.trim().lowercase(Locale.ROOT))) {
            throw NonRetryableException("Invalid pack SHA-256")
        }
    }

    @Throws(IOException::class)
    private fun streamAndVerifyToFile(
        input: InputStream,
        tmpFile: File,
        expectedSize: Long,
        expectedSha256: String,
        label: String
    ) {
        val normalizedExpected = expectedSha256.trim().lowercase(Locale.ROOT)
        val md = MessageDigest.getInstance("SHA-256")
        var bytesRead = 0L
        FileOutputStream(tmpFile, false).use { fos ->
            val buf = ByteArray(16 * 1024)
            while (true) {
                val n = input.read(buf)
                if (n < 0) break
                if (n == 0) continue
                bytesRead += n.toLong()
                if (bytesRead > MAX_PACK_BYTES) {
                    throw NonRetryableException("Download exceeded 64 MiB limit for $label")
                }
                if (bytesRead > expectedSize) {
                    throw NonRetryableException("Download size mismatch for $label: expected $expectedSize, got >$bytesRead")
                }
                fos.write(buf, 0, n)
                md.update(buf, 0, n)
            }
            fos.flush()
        }
        if (bytesRead != expectedSize) {
            throw NonRetryableException("Download size mismatch for $label: expected $expectedSize, got $bytesRead")
        }
        val actualSha256 = md.digest().toLowerHex()
        if (actualSha256 != normalizedExpected) {
            throw NonRetryableException("SHA-256 mismatch for $label")
        }
    }

    @Throws(IOException::class)
    private fun moveVerifiedTempIntoPlace(tmpFile: File, destZip: File, expectedSize: Long) {
        if (destZip.exists() && !destZip.delete()) {
            throw IOException("Cannot replace destination ZIP: ${destZip.name}")
        }
        if (!tmpFile.renameTo(destZip)) {
            tmpFile.copyTo(destZip, overwrite = true)
            tmpFile.delete()
        }
        if (!destZip.isFile || destZip.length() != expectedSize) {
            destZip.delete()
            throw IOException("Finalized ZIP size mismatch: ${destZip.name}")
        }
    }

    private fun validateRelativeArchivePath(rawName: String, allowTrailingSlash: Boolean): String {
        if (rawName.isEmpty() || rawName.startsWith("/") || rawName.startsWith("\\") ||
            rawName.contains('\\') || rawName.contains(':') || rawName.contains("..") ||
            rawName.any { it.code < 0x20 }
        ) {
            throw IOException("Unsafe path in save pack: $rawName")
        }
        val cleaned = if (allowTrailingSlash) rawName.removeSuffix("/") else rawName
        if (cleaned.isEmpty() || cleaned.endsWith("/")) {
            throw IOException("Unsafe path in save pack: $rawName")
        }
        val segments = cleaned.split('/')
        for (seg in segments) {
            if (seg.isEmpty() || seg == "." || seg == ".." || seg.startsWith(".")) {
                throw IOException("Unsafe path segment in save pack: $rawName")
            }
        }
        return cleaned
    }

    @Throws(IOException::class)
    fun extractVerifiedZipToStaging(zipFile: File, stagingDir: File): List<String> {
        if (!zipFile.isFile) {
            throw IOException("Save pack archive does not exist: ${zipFile.name}")
        }
        if (!stagingDir.isDirectory && !stagingDir.mkdirs()) {
            throw IOException("Cannot create staging directory: $stagingDir")
        }
        val stagingCanonical = stagingDir.canonicalFile
        val stagingPrefix = stagingCanonical.path + File.separator
        val extracted = mutableListOf<String>()
        val seenLowerPaths = HashSet<String>()
        var totalUncompressedBytes = 0L

        try {
            ZipInputStream(FileInputStream(zipFile).buffered(), Charsets.UTF_8).use { zis ->
                val buf = ByteArray(16 * 1024)
                while (true) {
                    val entry = zis.nextEntry ?: break
                    try {
                        val rawName = entry.name
                        if (entry.isDirectory) {
                            validateRelativeArchivePath(rawName, allowTrailingSlash = true)
                            continue
                        }
                        val relPath = validateRelativeArchivePath(rawName, allowTrailingSlash = false)
                        if (extracted.size >= MAX_EXTRACTED_FILES) {
                            throw IOException("Save pack exceeds max file limit ($MAX_EXTRACTED_FILES)")
                        }
                        val lowerPath = relPath.lowercase(Locale.ROOT)
                        if (!seenLowerPaths.add(lowerPath)) {
                            throw IOException("Duplicate file in save pack: $relPath")
                        }
                        val outFile = File(stagingCanonical, relPath).canonicalFile
                        if (!outFile.path.startsWith(stagingPrefix)) {
                            throw IOException("Path escapes staging directory: $rawName")
                        }
                        val outParent = outFile.parentFile
                            ?: throw IOException("Invalid entry parent: $rawName")
                        if (outParent.exists() && !outParent.isDirectory) {
                            throw IOException("Path conflict in save pack: $relPath")
                        }
                        if (!outParent.isDirectory && !outParent.mkdirs()) {
                            throw IOException("Cannot create staging subdirectory: $outParent")
                        }
                        if (outFile.isDirectory) {
                            throw IOException("Path conflict in save pack: $relPath")
                        }

                        FileOutputStream(outFile, false).buffered().use { out ->
                            while (true) {
                                val n = zis.read(buf)
                                if (n < 0) break
                                if (n == 0) continue
                                totalUncompressedBytes += n.toLong()
                                if (totalUncompressedBytes > MAX_EXTRACTED_BYTES) {
                                    throw IOException("Save pack exceeds max uncompressed size (128 MiB)")
                                }
                                out.write(buf, 0, n)
                            }
                        }
                        if (entry.time > 0L) {
                            outFile.setLastModified(entry.time)
                        }
                        extracted.add(relPath)
                    } finally {
                        zis.closeEntry()
                    }
                }
            }
            if (extracted.isEmpty()) {
                throw IOException("Save pack contains no regular files")
            }
            return extracted
        } catch (t: Throwable) {
            stagingCanonical.listFiles()?.forEach { it.deleteRecursively() }
            throw t
        }
    }

    @JvmOverloads
    @Throws(IOException::class)
    fun installVerifiedStagingIntoSaveDir(
        stagingDir: File,
        saveDir: File,
        mirrorExistingSaveData: Boolean = false
    ): Int {
        if (!stagingDir.isDirectory) {
            throw IOException("Staging directory does not exist: $stagingDir")
        }
        if (Files.isSymbolicLink(saveDir.toPath())) {
            throw IOException("Refusing to write into symbolic link save directory: $saveDir")
        }
        if (!saveDir.isDirectory && !saveDir.mkdirs()) {
            throw IOException("Cannot create save directory: $saveDir")
        }
        val stagingCanonical = stagingDir.canonicalFile
        val saveCanonical = saveDir.canonicalFile
        val savePrefix = saveCanonical.path + File.separator

        val mirrorSaveDataDir = if (mirrorExistingSaveData) {
            val candidate = File(saveCanonical, "SaveData")
            if (!Files.isSymbolicLink(candidate.toPath()) && candidate.isDirectory) {
                val resolved = candidate.canonicalFile
                if (resolved.path.startsWith(savePrefix)) resolved else null
            } else {
                null
            }
        } else {
            null
        }
        val mirrorPrefix = mirrorSaveDataDir?.let { it.path + File.separator }

        val stagedFiles = stagingCanonical.walkTopDown()
            .filter { it.isFile }
            .sortedBy { it.relativeTo(stagingCanonical).invariantSeparatorsPath }
            .toList()
        if (stagedFiles.isEmpty()) {
            throw IOException("No staged save files to install")
        }

        val plannedWrites = ArrayList<Triple<File, File, File?>>(stagedFiles.size)
        for (srcFile in stagedFiles) {
            val relPath = validateRelativeArchivePath(
                srcFile.relativeTo(stagingCanonical).invariantSeparatorsPath,
                allowTrailingSlash = false
            )
            var check = saveCanonical
            for (segment in relPath.split('/')) {
                check = File(check, segment)
                if (Files.isSymbolicLink(check.toPath())) {
                    throw IOException("Refusing to write through symbolic link: $relPath")
                }
            }
            val destFile = check.canonicalFile
            if (!destFile.path.startsWith(savePrefix)) {
                throw IOException("Refusing to write outside save directory: $relPath")
            }
            val mirrorDest = if (mirrorSaveDataDir != null && mirrorPrefix != null &&
                !relPath.contains('/') && !relPath.equals("SaveData", ignoreCase = true)
            ) {
                val rawMirror = File(mirrorSaveDataDir, relPath)
                if (Files.isSymbolicLink(rawMirror.toPath())) {
                    throw IOException("Refusing to write through symbolic link: SaveData/$relPath")
                }
                val resolvedMirror = rawMirror.canonicalFile
                if (!resolvedMirror.path.startsWith(mirrorPrefix)) {
                    throw IOException("Refusing to write outside SaveData directory: $relPath")
                }
                resolvedMirror
            } else {
                null
            }
            plannedWrites.add(Triple(srcFile, destFile, mirrorDest))
        }

        var installedCount = 0
        for ((srcFile, destFile, mirrorDest) in plannedWrites) {
            val destParent = destFile.parentFile
                ?: throw IOException("Invalid destination parent for ${destFile.name}")
            if (!destParent.isDirectory && !destParent.mkdirs()) {
                throw IOException("Cannot create save subdirectory: $destParent")
            }
            atomicWriteFile(srcFile, destFile)
            if (mirrorDest != null) {
                atomicWriteFile(srcFile, mirrorDest)
            }
            installedCount++
        }
        return installedCount
    }

    @Throws(IOException::class)
    private fun atomicWriteFile(srcFile: File, destFile: File) {
        val parent = destFile.parentFile ?: throw IOException("Destination has no parent directory")
        val tmpFile = File(parent, ".allcg_${System.nanoTime()}.tmp")
        var backupFile: File? = null
        try {
            FileInputStream(srcFile).use { input ->
                FileOutputStream(tmpFile, false).use { output ->
                    val buf = ByteArray(16 * 1024)
                    while (true) {
                        val n = input.read(buf)
                        if (n < 0) break
                        if (n == 0) continue
                        output.write(buf, 0, n)
                    }
                    output.flush()
                    try {
                        output.fd.sync()
                    } catch (_: IOException) {
                    }
                }
            }
            val srcMtime = srcFile.lastModified()
            if (srcMtime > 0L) {
                tmpFile.setLastModified(srcMtime)
            }
            if (!tmpFile.renameTo(destFile)) {
                if (destFile.exists()) {
                    val bak = File(parent, ".allcg_${System.nanoTime()}.bak")
                    if (destFile.renameTo(bak)) {
                        backupFile = bak
                        if (!tmpFile.renameTo(destFile)) {
                            try {
                                if (bak.renameTo(destFile)) {
                                    backupFile = null
                                }
                            } catch (_: Throwable) {
                            }
                            throw IOException("Cannot replace save file: ${destFile.name}")
                        }
                        bak.delete()
                        backupFile = null
                    } else {
                        // Fallback when rename-over-existing is unsupported on shared storage.
                        tmpFile.copyTo(destFile, overwrite = true)
                        if (srcMtime > 0L) {
                            destFile.setLastModified(srcMtime)
                        }
                        tmpFile.delete()
                    }
                } else {
                    tmpFile.copyTo(destFile, overwrite = true)
                    if (srcMtime > 0L) {
                        destFile.setLastModified(srcMtime)
                    }
                    tmpFile.delete()
                }
            }
        } catch (t: Throwable) {
            tmpFile.delete()
            val bak = backupFile
            if (bak != null && bak.exists() && !destFile.exists()) {
                try {
                    bak.renameTo(destFile)
                } catch (_: Throwable) {
                }
            }
            throw t
        } finally {
            if (tmpFile.exists()) tmpFile.delete()
        }
    }

    private fun ByteArray.toLowerHex(): String {
        val chars = CharArray(size * 2)
        val hex = "0123456789abcdef"
        for (i in indices) {
            val v = this[i].toInt() and 0xFF
            chars[i * 2] = hex[v ushr 4]
            chars[i * 2 + 1] = hex[v and 0x0F]
        }
        return String(chars)
    }
}
