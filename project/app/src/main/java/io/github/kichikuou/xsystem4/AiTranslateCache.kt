package io.github.kichikuou.xsystem4

import android.content.Context
import org.json.JSONObject
import java.io.BufferedReader
import java.io.BufferedWriter
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.InputStreamReader
import java.io.OutputStreamWriter
import java.io.RandomAccessFile
import java.security.MessageDigest

/**
 * Per-game persistent LRU translation cache stored in app-private storage as an
 * append-only JSONL journal (`filesDir/ai_translate_cache/<hash>.jsonl`) with
 * seamless read/migration support for legacy `<hash>.json` snapshots.
 *
 * Flushing appends only newly written/removed entries in O(delta) time and compacts
 * atomically once journal records exceed `2 * MAX_ENTRIES`, avoiding O(N) full-file
 * rewrites on every 5-second flush.
 */
class AiTranslateCache private constructor(
    private val cacheFile: File,
    private val journalFile: File,
    private val clearGenFile: File,
    private val maxEntries: Int = MAX_ENTRIES
) {
    private data class DiskLoadResult(
        val entries: LinkedHashMap<String, String>,
        val recordCount: Int,
        val needsLeadingNewline: Boolean
    )

    companion object {
        private const val CACHE_DIR_NAME = "ai_translate_cache"
        internal const val MAX_ENTRIES = 5000

        fun open(context: Context, gameKey: String): AiTranslateCache {
            val file = cacheFileFor(context, gameKey)
            val journal = journalFileFor(context, gameKey)
            val genFile = clearGenFileFor(context, gameKey)
            return AiTranslateCache(file, journal, genFile, MAX_ENTRIES).apply { loadFromDisk() }
        }

        internal fun openForTest(context: Context, gameKey: String, maxEntries: Int): AiTranslateCache {
            val file = cacheFileFor(context, gameKey)
            val journal = journalFileFor(context, gameKey)
            val genFile = clearGenFileFor(context, gameKey)
            return AiTranslateCache(file, journal, genFile, maxEntries.coerceAtLeast(1)).apply { loadFromDisk() }
        }

        fun count(context: Context, gameKey: String?): Int {
            val norm = AiTranslateConfig.normalizeGameKey(gameKey) ?: return 0
            val legacyFile = cacheFileFor(context, norm)
            val journal = journalFileFor(context, norm)
            if (!legacyFile.isFile && !journal.isFile) return 0
            return readEntriesFromDisk(legacyFile, journal, MAX_ENTRIES).entries.size
        }

        fun clear(context: Context, gameKey: String?): Boolean {
            val norm = AiTranslateConfig.normalizeGameKey(gameKey) ?: return false
            val file = cacheFileFor(context, norm)
            val journal = journalFileFor(context, norm)
            return clearFiles(file, journal, clearGenFileFor(context, norm))
        }

        @JvmOverloads
        fun buildKey(
            sourceText: String,
            targetLanguage: String,
            glossary: String,
            customPrompt: String = "",
            sourceLanguage: String = AiTranslateConfig.SOURCE_AUTO,
            model: String = ""
        ): String {
            val normalizedSource = normalizeSource(sourceText)
            val normGlossary = glossary.trim()
            val normPrompt = customPrompt.trim()
            val normSourceLang = sourceLanguage.trim().ifEmpty { AiTranslateConfig.SOURCE_AUTO }
            val normModel = model.trim()
            val payload = "${targetLanguage.trim()}\u0000$normSourceLang\u0000$normModel\u0000$normGlossary\u0000$normPrompt\u0000$normalizedSource"
            return sha256Hex(payload)
        }

        /**
         * Legacy v1 cache key format used prior to adding sourceLanguage/model/customPrompt
         * scoping. Kept for transparent read fallback so existing user caches remain warm.
         */
        fun buildLegacyKey(
            sourceText: String,
            targetLanguage: String,
            glossary: String
        ): String {
            val normalizedSource = normalizeSource(sourceText)
            val normGlossary = glossary.trim()
            val payload = "${targetLanguage.trim()}\u0000$normGlossary\u0000$normalizedSource"
            return sha256Hex(payload)
        }

        fun normalizeSource(sourceText: String): String =
            sourceText.replace("\r\n", "\n").replace('\r', '\n').trim()

        internal fun cacheFileFor(context: Context, gameKey: String): File {
            val dir = File(context.applicationContext.filesDir, CACHE_DIR_NAME)
            val safeId = sha256Hex(gameKey.trim().lowercase()).take(24)
            return File(dir, "cache_$safeId.json")
        }

        internal fun journalFileFor(context: Context, gameKey: String): File {
            val dir = File(context.applicationContext.filesDir, CACHE_DIR_NAME)
            val safeId = sha256Hex(gameKey.trim().lowercase()).take(24)
            return File(dir, "cache_$safeId.jsonl")
        }

        internal fun clearGenFileFor(context: Context, gameKey: String): File {
            val dir = File(context.applicationContext.filesDir, CACHE_DIR_NAME)
            val safeId = sha256Hex(gameKey.trim().lowercase()).take(24)
            return File(dir, "cache_$safeId.gen")
        }

        private fun applyPrivatePermissions(file: File) {
            try {
                file.setReadable(false, false)
                file.setReadable(true, true)
                file.setWritable(false, false)
                file.setWritable(true, true)
            } catch (_: Throwable) {
            }
        }

        private fun readEntriesFromDisk(
            legacyFile: File,
            journal: File,
            maxEntries: Int
        ): DiskLoadResult {
            val loaded = object : LinkedHashMap<String, String>(128, 0.75f, true) {
                override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, String>?): Boolean =
                    size > maxEntries
            }
            var recordCount = 0
            var needsLeadingNewline = false

            if (legacyFile.isFile) {
                try {
                    val root = JSONObject(legacyFile.readText(Charsets.UTF_8))
                    val mapObj = root.optJSONObject("entries")
                    if (mapObj != null) {
                        val keys = mapObj.keys()
                        while (keys.hasNext()) {
                            val k = keys.next()
                            val v = mapObj.optString(k, "")
                            if (v.isNotEmpty()) {
                                loaded[k] = v
                                recordCount++
                            }
                        }
                    }
                } catch (_: Throwable) {
                    // Ignore corrupt legacy file and still attempt to read any valid journal records.
                }
            }

            if (journal.isFile) {
                val len = journal.length()
                if (len > 0L) {
                    try {
                        RandomAccessFile(journal, "r").use { raf ->
                            raf.seek(len - 1L)
                            needsLeadingNewline = raf.read() != '\n'.code
                        }
                    } catch (_: Throwable) {
                        needsLeadingNewline = true
                    }
                }
                try {
                    BufferedReader(InputStreamReader(FileInputStream(journal), Charsets.UTF_8)).use { reader ->
                        while (true) {
                            val line = reader.readLine() ?: break
                            val trimmed = line.trim()
                            if (trimmed.isEmpty()) continue
                            recordCount++
                            val obj = try {
                                JSONObject(trimmed)
                            } catch (_: Throwable) {
                                // Cleanly ignore truncated/corrupted journal line (e.g. crash mid-write).
                                continue
                            }
                            val k = obj.optString("k", "")
                            if (k.isEmpty()) continue
                            if (obj.optBoolean("d", false)) {
                                loaded.remove(k)
                            } else {
                                val v = obj.optString("v", "")
                                if (v.isNotEmpty()) {
                                    loaded[k] = v
                                }
                            }
                        }
                    }
                } catch (_: Throwable) {
                }
            }

            return DiskLoadResult(loaded, recordCount, needsLeadingNewline)
        }

        private fun readClearGen(file: File): String = try {
            if (file.isFile) file.readText(Charsets.UTF_8).trim() else ""
        } catch (_: Throwable) {
            ""
        }

        // Serialize disk publication with settings-process clears. The JVM monitor also
        // prevents overlapping FileLocks when two game-process flushes finish together.
        @Synchronized
        private fun <T> withPublicationLock(gen: File, action: () -> T): T {
            gen.parentFile?.mkdirs()
            return RandomAccessFile(File(gen.path + ".lock"), "rw").use { file ->
                val fileLock = file.channel.lock()
                try {
                    action()
                } finally {
                    fileLock.release()
                }
            }
        }

        private fun clearFiles(cache: File, journal: File, gen: File): Boolean = try {
            withPublicationLock(gen) {
                val deletedLegacy = !cache.exists() || cache.delete()
                val deletedJournal = !journal.exists() || journal.delete()
                gen.writeText("${System.currentTimeMillis()}:${System.nanoTime()}", Charsets.UTF_8)
                deletedLegacy && deletedJournal
            }
        } catch (_: java.io.IOException) {
            false
        }

        private val HEX_CHARS = "0123456789abcdef".toCharArray()
        private val SHA256_DIGEST = object : ThreadLocal<MessageDigest>() {
            override fun initialValue(): MessageDigest = MessageDigest.getInstance("SHA-256")
        }

        private fun sha256Hex(input: String): String {
            val md = SHA256_DIGEST.get() ?: MessageDigest.getInstance("SHA-256")
            md.reset()
            val digest = md.digest(input.toByteArray(Charsets.UTF_8))
            val chars = CharArray(digest.size * 2)
            for (i in digest.indices) {
                val v = digest[i].toInt() and 0xFF
                chars[i * 2] = HEX_CHARS[v ushr 4]
                chars[i * 2 + 1] = HEX_CHARS[v and 0x0F]
            }
            return String(chars)
        }
    }

    private val lock = Any()
    private val entries = object : LinkedHashMap<String, String>(128, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, String>?): Boolean {
            if (size > maxEntries) {
                eldest?.key?.let { sanitizedKeys.remove(it) }
                return true
            }
            return false
        }
    }
    private val sanitizedKeys = HashSet<String>(256)
    // Pending incremental mutations since the last flush: non-null = put, null = delete tombstone.
    private val pendingJournalOps = LinkedHashMap<String, String?>()
    private var journalRecordCount = 0
    private var journalNeedsLeadingNewline = false
    private var dirty = false
    @Volatile
    private var loadedClearGen: String = ""

    @Volatile
    internal var invalidated = false
        private set

    fun wasClearedExternally(): Boolean = invalidated || readClearGen(clearGenFile) != loadedClearGen

    private fun invalidateLocked() {
        // Keep the clear visible until the owner has also discarded its fast hits and context.
        invalidated = true
        entries.clear()
        sanitizedKeys.clear()
        pendingJournalOps.clear()
        journalRecordCount = 0
        journalNeedsLeadingNewline = false
        dirty = false
    }

    fun getByKey(key: String, legacyKey: String? = null): String? = synchronized(lock) {
        entries[key]?.let { return@synchronized it }
        if (legacyKey != null) {
            entries[legacyKey]?.let { hit ->
                entries[key] = hit
                return@synchronized hit
            }
        }
        null
    }

    fun isKeySanitized(key: String): Boolean = synchronized(lock) {
        sanitizedKeys.contains(key)
    }

    fun markKeySanitized(key: String) = synchronized(lock) {
        if (entries.containsKey(key)) {
            sanitizedKeys.add(key)
        }
    }

    @JvmOverloads
    fun putByKey(key: String, translated: String, sanitized: Boolean = true) = synchronized(lock) {
        if (invalidated) return@synchronized
        val clean = translated.trim()
        if (clean.isEmpty()) return
        entries[key] = clean
        if (sanitized) {
            sanitizedKeys.add(key)
        } else {
            sanitizedKeys.remove(key)
        }
        pendingJournalOps[key] = clean
        dirty = true
    }

    fun removeByKey(key: String, legacyKey: String? = null): Boolean = synchronized(lock) {
        var removed = false
        if (entries.remove(key) != null) {
            sanitizedKeys.remove(key)
            pendingJournalOps[key] = null
            removed = true
        }
        if (legacyKey != null && entries.remove(legacyKey) != null) {
            sanitizedKeys.remove(legacyKey)
            pendingJournalOps[legacyKey] = null
            removed = true
        }
        if (removed) {
            dirty = true
        }
        removed
    }

    @JvmOverloads
    fun get(
        sourceText: String,
        targetLanguage: String,
        glossary: String,
        customPrompt: String = "",
        sourceLanguage: String = AiTranslateConfig.SOURCE_AUTO,
        model: String = ""
    ): String? {
        val key = buildKey(sourceText, targetLanguage, glossary, customPrompt, sourceLanguage, model)
        val normSource = sourceLanguage.trim().ifEmpty { AiTranslateConfig.SOURCE_AUTO }
        val legacyKey = if (customPrompt.isBlank() && normSource == AiTranslateConfig.SOURCE_AUTO) {
            buildLegacyKey(sourceText, targetLanguage, glossary)
        } else {
            null
        }
        return getByKey(key, legacyKey)
    }

    @JvmOverloads
    fun put(
        sourceText: String,
        targetLanguage: String,
        glossary: String,
        translated: String,
        customPrompt: String = "",
        sourceLanguage: String = AiTranslateConfig.SOURCE_AUTO,
        model: String = ""
    ) {
        putByKey(buildKey(sourceText, targetLanguage, glossary, customPrompt, sourceLanguage, model), translated)
    }

    fun size(): Int = synchronized(lock) { entries.size }

    @Synchronized
    fun clearAll() = synchronized(lock) {
        entries.clear()
        sanitizedKeys.clear()
        pendingJournalOps.clear()
        journalRecordCount = 0
        journalNeedsLeadingNewline = false
        dirty = false
        if (clearFiles(cacheFile, journalFile, clearGenFile)) {
            loadedClearGen = readClearGen(clearGenFile)
            invalidated = false
        }
    }

    // Only other flushes and clearAll share this monitor. In-memory hits never wait for disk I/O.
    @Synchronized
    fun flushToDisk() {
        if (wasClearedExternally()) {
            synchronized(lock) { invalidateLocked() }
            return
        }
        val shouldCompact: Boolean
        val opsToAppend: LinkedHashMap<String, String?>?
        val fullSnapshot: LinkedHashMap<String, String>?
        val prependNewline: Boolean
        synchronized(lock) {
            if (!dirty && pendingJournalOps.isEmpty()) return
            val projectedRecords = journalRecordCount + pendingJournalOps.size
            shouldCompact = projectedRecords > maxEntries * 2
            if (shouldCompact) {
                fullSnapshot = LinkedHashMap(entries)
                opsToAppend = null
                prependNewline = false
            } else {
                opsToAppend = LinkedHashMap(pendingJournalOps)
                fullSnapshot = null
                prependNewline = journalNeedsLeadingNewline
            }
            pendingJournalOps.clear()
            dirty = false
        }
        val parent = journalFile.parentFile ?: return
        if (!parent.isDirectory) {
            parent.mkdirs()
        }
        if (shouldCompact && fullSnapshot != null) {
            compactToDisk(parent, fullSnapshot)
        } else if (opsToAppend != null && opsToAppend.isNotEmpty()) {
            appendOpsToDisk(opsToAppend, prependNewline)
        }
    }

    private fun appendOpsToDisk(opsToAppend: LinkedHashMap<String, String?>, prependNewline: Boolean) {
        val sb = StringBuilder(opsToAppend.size * 96)
        if (prependNewline) {
            sb.append('\n')
        }
        for ((k, v) in opsToAppend) {
            val rec = JSONObject().put("k", k)
            if (v == null) {
                rec.put("d", true)
            } else {
                rec.put("v", v)
            }
            sb.append(rec.toString()).append('\n')
        }
        val bytes = sb.toString().toByteArray(Charsets.UTF_8)
        try {
            withPublicationLock(clearGenFile) {
                if (wasClearedExternally()) {
                    synchronized(lock) { invalidateLocked() }
                    return@withPublicationLock
                }
                val existed = journalFile.exists()
                val preAppendLength = if (existed) journalFile.length() else 0L
                val writeBytes = if (prependNewline && preAppendLength == 0L && bytes.isNotEmpty() && bytes[0] == '\n'.code.toByte()) {
                    bytes.copyOfRange(1, bytes.size)
                } else {
                    bytes
                }
                FileOutputStream(journalFile, true).use { fos ->
                    try {
                        fos.write(writeBytes)
                        fos.flush()
                    } catch (writeErr: Throwable) {
                        try {
                            fos.channel.truncate(preAppendLength)
                        } catch (_: Throwable) {
                        }
                        throw writeErr
                    }
                }
                if (!existed) {
                    applyPrivatePermissions(journalFile)
                }
                synchronized(lock) {
                    if (!invalidated) {
                        journalRecordCount += opsToAppend.size
                        journalNeedsLeadingNewline = false
                    }
                }
            }
        } catch (_: Throwable) {
            synchronized(lock) {
                if (!invalidated) {
                    for ((k, v) in opsToAppend) {
                        if (!pendingJournalOps.containsKey(k)) {
                            pendingJournalOps[k] = v
                        }
                    }
                    // Force a newline boundary check/prefix on retry in case a partial write could not be truncated.
                    if (journalFile.exists() && journalFile.length() > 0L) {
                        journalNeedsLeadingNewline = true
                    }
                    dirty = true
                }
            }
        }
    }

    private fun compactToDisk(parent: File, fullSnapshot: LinkedHashMap<String, String>) {
        val tmp = File(parent, "${journalFile.name}.${System.nanoTime()}.tmp")
        try {
            BufferedWriter(OutputStreamWriter(FileOutputStream(tmp), Charsets.UTF_8)).use { writer ->
                for ((k, v) in fullSnapshot) {
                    writer.write(JSONObject().put("k", k).put("v", v).toString())
                    writer.newLine()
                }
                writer.flush()
            }
            applyPrivatePermissions(tmp)
            withPublicationLock(clearGenFile) {
                if (wasClearedExternally()) {
                    synchronized(lock) { invalidateLocked() }
                } else if (tmp.renameTo(journalFile)) {
                    if (cacheFile.exists()) {
                        cacheFile.delete()
                    }
                    synchronized(lock) {
                        if (!invalidated) {
                            journalRecordCount = fullSnapshot.size
                            journalNeedsLeadingNewline = false
                        }
                    }
                } else {
                    synchronized(lock) {
                        if (!invalidated) {
                            journalRecordCount = maxEntries * 2 + 1
                            dirty = true
                        }
                    }
                }
            }
        } catch (_: Throwable) {
            synchronized(lock) {
                if (!invalidated) {
                    journalRecordCount = maxEntries * 2 + 1
                    dirty = true
                }
            }
        } finally {
            if (tmp.exists()) {
                tmp.delete()
            }
        }
    }

    private fun loadFromDisk() = synchronized(lock) {
        entries.clear()
        sanitizedKeys.clear()
        pendingJournalOps.clear()
        dirty = false
        loadedClearGen = readClearGen(clearGenFile)
        val loaded = readEntriesFromDisk(cacheFile, journalFile, maxEntries)
        entries.putAll(loaded.entries)
        journalRecordCount = loaded.recordCount
        journalNeedsLeadingNewline = loaded.needsLeadingNewline
    }
}
