package io.github.kichikuou.xsystem4

import android.content.Context
import org.json.JSONObject
import java.io.File
import java.security.MessageDigest

/**
 * Per-game persistent LRU translation cache stored in app-private storage
 * (`filesDir/ai_translate_cache/<hash>.json`).
 *
 * Repeated lines (save/load, re-reading, repeated combat/system prompts) resolve
 * immediately without spending API calls or tokens.
 */
class AiTranslateCache private constructor(
    private val cacheFile: File
) {
    companion object {
        private const val CACHE_DIR_NAME = "ai_translate_cache"
        private const val MAX_ENTRIES = 5000

        fun open(context: Context, gameKey: String): AiTranslateCache {
            val file = cacheFileFor(context, gameKey)
            return AiTranslateCache(file).apply { loadFromDisk() }
        }

        fun count(context: Context, gameKey: String?): Int {
            val norm = AiTranslateConfig.normalizeGameKey(gameKey) ?: return 0
            val file = cacheFileFor(context, norm)
            if (!file.isFile) return 0
            return try {
                val root = JSONObject(file.readText(Charsets.UTF_8))
                root.optJSONObject("entries")?.length() ?: 0
            } catch (_: Throwable) {
                0
            }
        }

        fun clear(context: Context, gameKey: String?): Boolean {
            val norm = AiTranslateConfig.normalizeGameKey(gameKey) ?: return false
            val file = cacheFileFor(context, norm)
            return !file.exists() || file.delete()
        }

        fun buildKey(sourceText: String, targetLanguage: String, glossary: String): String {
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

        private fun sha256Hex(input: String): String {
            val digest = MessageDigest.getInstance("SHA-256").digest(input.toByteArray(Charsets.UTF_8))
            val sb = StringBuilder(digest.size * 2)
            for (b in digest) {
                val v = b.toInt() and 0xFF
                sb.append("0123456789abcdef"[v ushr 4])
                sb.append("0123456789abcdef"[v and 0x0F])
            }
            return sb.toString()
        }
    }

    private val lock = Any()
    private val entries = object : LinkedHashMap<String, String>(128, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, String>?): Boolean =
            size > MAX_ENTRIES
    }
    private var dirty = false

    fun get(sourceText: String, targetLanguage: String, glossary: String): String? = synchronized(lock) {
        entries[buildKey(sourceText, targetLanguage, glossary)]
    }

    fun put(sourceText: String, targetLanguage: String, glossary: String, translated: String) = synchronized(lock) {
        val clean = translated.trim()
        if (clean.isEmpty()) return
        entries[buildKey(sourceText, targetLanguage, glossary)] = clean
        dirty = true
    }

    fun size(): Int = synchronized(lock) { entries.size }

    fun clearAll() = synchronized(lock) {
        entries.clear()
        dirty = false
        if (cacheFile.exists()) {
            cacheFile.delete()
        }
    }

    fun flushToDisk() {
        val snapshot: LinkedHashMap<String, String>
        synchronized(lock) {
            if (!dirty) return
            snapshot = LinkedHashMap(entries)
            dirty = false
        }
        val parent = cacheFile.parentFile ?: return
        if (!parent.isDirectory) {
            parent.mkdirs()
        }
        val obj = JSONObject()
        val mapObj = JSONObject()
        for ((k, v) in snapshot) {
            mapObj.put(k, v)
        }
        obj.put("version", 1)
        obj.put("entries", mapObj)
        val tmp = File(parent, "${cacheFile.name}.${System.nanoTime()}.tmp")
        try {
            tmp.writeText(obj.toString(), Charsets.UTF_8)
            try {
                tmp.setReadable(false, false)
                tmp.setReadable(true, true)
                tmp.setWritable(false, false)
                tmp.setWritable(true, true)
            } catch (_: Throwable) {
            }
            if (!tmp.renameTo(cacheFile)) {
                cacheFile.writeText(obj.toString(), Charsets.UTF_8)
            }
        } catch (_: Throwable) {
            synchronized(lock) { dirty = true }
        } finally {
            if (tmp.exists()) {
                tmp.delete()
            }
        }
    }

    private fun loadFromDisk() = synchronized(lock) {
        entries.clear()
        dirty = false
        if (!cacheFile.isFile) return
        try {
            val root = JSONObject(cacheFile.readText(Charsets.UTF_8))
            val mapObj = root.optJSONObject("entries") ?: return
            val keys = mapObj.keys()
            while (keys.hasNext()) {
                val k = keys.next()
                val v = mapObj.optString(k, "")
                if (v.isNotEmpty()) {
                    entries[k] = v
                }
            }
        } catch (_: Throwable) {
            entries.clear()
        }
    }
}
