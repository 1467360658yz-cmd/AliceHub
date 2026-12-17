package io.github.kichikuou.xsystem4

import android.content.Context
import android.os.Process
import org.json.JSONObject
import java.io.File
import java.security.MessageDigest
import java.util.Locale
import java.util.concurrent.atomic.AtomicLong

/**
 * Per-game, per-font overrides of the font size, letter spacing, line spacing and
 * text overflow guard.
 *
 * Persisted as an atomic JSON file in `context.filesDir` ([FILE_NAME]) so both the
 * launcher process and the `:game` process read consistent, up-to-date values
 * without `SharedPreferences` cross-process cache staleness or races.
 *
 * A font is identified by the MD5 of its file contents, not by its file name:
 * two files with the same name but different content are different fonts, and a
 * renamed file keeps its settings. The system default font uses the id
 * [DEFAULT_FONT_ID].
 *
 * A missing field means "inherit the per-game value" (font size falls back to the
 * existing per-game font scale, letter spacing to its per-game value, line spacing
 * to 100%, the overflow guard defaults to on).
 */
object FontAdjustments {
    const val FILE_NAME = "font_adjustments.json"
    const val MD5_CACHE_FILE_NAME = "font_md5_cache.json"
    private const val MAX_PERSISTED_MD5_ENTRIES = 128
    private const val LEGACY_PREFS_NAME = "alicehub_font_adjustments"
    private const val KEY_ENTRIES = "entries_v1"
    const val DEFAULT_FONT_ID = "default"
    private const val KEY_FONT_SIZE = "font_size"
    private const val KEY_LETTER_SPACING = "letter_spacing"
    private const val KEY_LINE_SPACING = "line_spacing"
    const val DEFAULT_LINE_SPACING_PCT = 100
    const val MIN_LINE_SPACING_PCT = 50
    const val MAX_LINE_SPACING_PCT = 200

    private const val KEY_OVERFLOW_GUARD = "overflow_guard"

    data class Values(
        val fontSizePercent: Int? = null,
        val letterSpacingPercent: Int? = null,
        val lineSpacingPercent: Int? = null,
        val overflowGuard: Boolean? = null,
    )

    private val md5Cache = HashMap<String, Triple<Long, Long, String>>()
    private val md5DiskLock = Any()
    private var md5DiskPath: String? = null
    private var md5DiskMtime: Long = -1L
    private var md5DiskLength: Long = -1L
    private var md5DiskEntries: JSONObject = JSONObject()
    private val tmpSeq = AtomicLong(0L)

    private fun readMd5DiskCacheLocked(context: Context): JSONObject {
        val file = File(context.applicationContext.filesDir, MD5_CACHE_FILE_NAME)
        if (!file.isFile) {
            md5DiskPath = null
            md5DiskMtime = -1L
            md5DiskLength = -1L
            md5DiskEntries = JSONObject()
            return md5DiskEntries
        }
        val path = file.absolutePath
        val mtime = file.lastModified()
        val len = file.length()
        if (md5DiskPath == path && md5DiskMtime == mtime && md5DiskLength == len) {
            return md5DiskEntries
        }
        val parsed = try {
            JSONObject(file.readText(Charsets.UTF_8))
        } catch (_: Throwable) {
            JSONObject()
        }
        md5DiskPath = path
        md5DiskMtime = mtime
        md5DiskLength = len
        md5DiskEntries = parsed
        return parsed
    }

    private fun writeMd5DiskCacheLocked(context: Context, entries: JSONObject) {
        val dir = context.applicationContext.filesDir
        val target = File(dir, MD5_CACHE_FILE_NAME)
        val pid = Process.myPid()
        val tid = Thread.currentThread().id
        val seq = tmpSeq.incrementAndGet()
        val tmp = File(dir, "$MD5_CACHE_FILE_NAME.$pid.$tid.$seq.tmp")
        val payload = entries.toString()
        try {
            dir.mkdirs()
            tmp.writeText(payload, Charsets.UTF_8)
            if (!tmp.renameTo(target)) {
                target.writeText(payload, Charsets.UTF_8)
            }
            if (target.isFile) {
                md5DiskPath = target.absolutePath
                md5DiskMtime = target.lastModified()
                md5DiskLength = target.length()
                md5DiskEntries = entries
            }
        } catch (_: Throwable) {
            md5DiskPath = null
            md5DiskMtime = -1L
            md5DiskLength = -1L
        } finally {
            if (tmp.exists()) {
                tmp.delete()
            }
        }
    }

    internal fun clearMemoryMd5CacheForTest() {
        synchronized(md5Cache) {
            md5Cache.clear()
        }
        synchronized(md5DiskLock) {
            md5DiskPath = null
            md5DiskMtime = -1L
            md5DiskLength = -1L
            md5DiskEntries = JSONObject()
        }
    }

    /**
     * Fast non-hashing lookup of a previously computed MD5 for [file] from in-memory or
     * persisted [MD5_CACHE_FILE_NAME], validated by `(length, lastModified)`.
     */
    fun peekCachedMd5(context: Context, file: File): String? {
        if (!file.isFile) return null
        val path = file.absolutePath
        val length = file.length()
        val modified = file.lastModified()
        synchronized(md5Cache) {
            md5Cache[path]?.let { (cachedLength, cachedModified, value) ->
                if (cachedLength == length && cachedModified == modified) return value
            }
        }
        val fromDisk = synchronized(md5DiskLock) {
            val disk = readMd5DiskCacheLocked(context)
            val obj = disk.optJSONObject(path) ?: return@synchronized null
            val cachedLength = obj.optLong("len", -1L)
            val cachedModified = obj.optLong("mtime", Long.MIN_VALUE)
            val hex = obj.optString("md5", "").takeIf { it.length == 32 }
            if (hex != null && cachedLength == length && cachedModified == modified) hex else null
        }
        if (fromDisk != null) {
            synchronized(md5Cache) {
                md5Cache[path] = Triple(length, modified, fromDisk)
            }
        }
        return fromDisk
    }

    /**
     * Non-hashing font ID lookup for [fontPath]: returns [DEFAULT_FONT_ID] for default font,
     * cached MD5 on hit, or `null` if the file has not yet been hashed for its current metadata.
     */
    fun peekCachedFontIdForPath(context: Context, fontPath: String?): String? {
        val path = fontPath?.trim()?.takeIf { it.isNotEmpty() } ?: return DEFAULT_FONT_ID
        return peekCachedMd5(context, File(path))
    }

    fun md5(context: Context, file: File): String? {
        if (!file.isFile) return null
        peekCachedMd5(context, file)?.let { return it }
        val length = file.length()
        val modified = file.lastModified()
        val hex = md5(file) ?: return null
        if (file.length() == length && file.lastModified() == modified) {
            val path = file.absolutePath
            synchronized(md5DiskLock) {
                val disk = readMd5DiskCacheLocked(context)
                val next = try {
                    JSONObject(disk.toString())
                } catch (_: Throwable) {
                    JSONObject()
                }
                if (next.length() >= MAX_PERSISTED_MD5_ENTRIES && !next.has(path)) {
                    val keys = next.keys()
                    if (keys.hasNext()) {
                        next.remove(keys.next())
                    }
                }
                next.put(
                    path,
                    JSONObject()
                        .put("len", length)
                        .put("mtime", modified)
                        .put("md5", hex)
                )
                writeMd5DiskCacheLocked(context, next)
            }
        }
        return hex
    }

    fun md5(file: File): String? {
        if (!file.isFile) return null
        val length = file.length()
        val modified = file.lastModified()
        synchronized(md5Cache) {
            md5Cache[file.absolutePath]?.let { (cachedLength, cachedModified, value) ->
                if (cachedLength == length && cachedModified == modified) return value
            }
        }
        val digest = try {
            MessageDigest.getInstance("MD5")
        } catch (_: Throwable) {
            return null
        }
        try {
            file.inputStream().use { input ->
                val buffer = ByteArray(64 * 1024)
                while (true) {
                    val n = input.read(buffer)
                    if (n < 0) break
                    digest.update(buffer, 0, n)
                }
            }
        } catch (_: Throwable) {
            return null
        }
        val hex = digest.digest().joinToString("") { String.format(Locale.ROOT, "%02x", it) }
        synchronized(md5Cache) {
            md5Cache[file.absolutePath] = Triple(length, modified, hex)
        }
        return hex
    }

    /** Resolves the font ID directly from an explicit font path (safe across processes). */
    fun fontIdForPath(fontPath: String?): String {
        val path = fontPath?.trim()?.takeIf { it.isNotEmpty() } ?: return DEFAULT_FONT_ID
        return md5(File(path)) ?: DEFAULT_FONT_ID
    }

    /** Resolves the font ID using the persisted cross-process MD5 cache when available. */
    fun fontIdForPath(context: Context, fontPath: String?): String {
        val path = fontPath?.trim()?.takeIf { it.isNotEmpty() } ?: return DEFAULT_FONT_ID
        return md5(context, File(path)) ?: DEFAULT_FONT_ID
    }

    /** MD5 of the font selected for this game, or [DEFAULT_FONT_ID] for the system default font. */
    fun fontId(context: Context, gameKey: String?): String {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return DEFAULT_FONT_ID
        return GameFontSettings.resolveFont(context, key)?.let { md5(context, it) } ?: DEFAULT_FONT_ID
    }

    private fun readEntriesLocked(context: Context): JSONObject {
        val appCtx = context.applicationContext
        val file = File(appCtx.filesDir, FILE_NAME)
        if (file.isFile) {
            return try {
                JSONObject(file.readText(Charsets.UTF_8))
            } catch (_: Throwable) {
                JSONObject()
            }
        }
        val raw = try {
            appCtx.getSharedPreferences(LEGACY_PREFS_NAME, Context.MODE_PRIVATE)
                .getString(KEY_ENTRIES, null)
        } catch (_: Throwable) {
            null
        } ?: return JSONObject()
        return try {
            JSONObject(raw)
        } catch (_: Throwable) {
            JSONObject()
        }
    }

    private fun writeEntriesLocked(context: Context, entries: JSONObject) {
        val dir = context.applicationContext.filesDir
        val target = File(dir, FILE_NAME)
        val pid = Process.myPid()
        val tid = Thread.currentThread().id
        val seq = tmpSeq.incrementAndGet()
        val tmp = File(dir, "$FILE_NAME.$pid.$tid.$seq.tmp")
        val payload = entries.toString()
        try {
            dir.mkdirs()
            tmp.writeText(payload, Charsets.UTF_8)
            if (!tmp.renameTo(target)) {
                target.writeText(payload, Charsets.UTF_8)
            }
        } catch (_: Throwable) {
        } finally {
            if (tmp.exists()) {
                tmp.delete()
            }
        }
    }

    private fun entryKey(gameKey: String, fontId: String): String = gameKey + "\u001f" + fontId

    private fun parseValues(entry: JSONObject?): Values {
        if (entry == null) return Values()
        val fontSize = if (entry.has(KEY_FONT_SIZE)) {
            (entry.opt(KEY_FONT_SIZE) as? Number)?.toInt()?.let(GameModifierBridge::clampFontScale)
        } else null
        val letterSpacing = if (entry.has(KEY_LETTER_SPACING)) {
            (entry.opt(KEY_LETTER_SPACING) as? Number)?.toInt()?.let(GameModifierBridge::clampLetterSpacing)
        } else null
        val lineSpacing = if (entry.has(KEY_LINE_SPACING)) {
            (entry.opt(KEY_LINE_SPACING) as? Number)?.toInt()?.let(::clampLineSpacing)
        } else null
        val overflowGuard = if (entry.has(KEY_OVERFLOW_GUARD)) {
            entry.opt(KEY_OVERFLOW_GUARD) as? Boolean
        } else null
        return Values(
            fontSizePercent = fontSize,
            letterSpacingPercent = letterSpacing,
            lineSpacingPercent = lineSpacing,
            overflowGuard = overflowGuard,
        )
    }

    @Synchronized
    fun getValuesForFontId(context: Context, gameKey: String?, fontId: String): Values {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return Values()
        val entry = readEntriesLocked(context).optJSONObject(entryKey(key, fontId))
        return parseValues(entry)
    }

    fun getValuesForPath(context: Context, gameKey: String?, fontPath: String?): Values =
        getValuesForFontId(context, gameKey, fontIdForPath(context, fontPath))

    fun getValues(context: Context, gameKey: String?): Values {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return Values()
        return getValuesForFontId(context, key, fontId(context, key))
    }

    @Synchronized
    private fun updateEntryLocked(
        context: Context,
        key: String,
        fontId: String,
        update: (JSONObject) -> Unit
    ) {
        val entries = readEntriesLocked(context)
        val name = entryKey(key, fontId)
        val entry = entries.optJSONObject(name) ?: JSONObject()
        update(entry)
        if (entry.length() == 0) entries.remove(name) else entries.put(name, entry)
        writeEntriesLocked(context, entries)
    }

    private fun updateEntryForFontId(
        context: Context,
        gameKey: String?,
        fontId: String,
        update: (JSONObject) -> Unit
    ) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        updateEntryLocked(context, key, fontId, update)
    }

    fun clampLineSpacing(pct: Int): Int = pct.coerceIn(MIN_LINE_SPACING_PCT, MAX_LINE_SPACING_PCT)

    fun setFontSizePercentForFontId(context: Context, gameKey: String?, fontId: String, pct: Int) {
        val clamped = GameModifierBridge.clampFontScale(pct)
        updateEntryForFontId(context, gameKey, fontId) { it.put(KEY_FONT_SIZE, clamped) }
    }

    fun setFontSizePercentForPath(context: Context, gameKey: String?, fontPath: String?, pct: Int) {
        setFontSizePercentForFontId(context, gameKey, fontIdForPath(context, fontPath), pct)
    }

    fun setFontSizePercent(context: Context, gameKey: String?, pct: Int) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        setFontSizePercentForFontId(context, key, fontId(context, key), pct)
    }

    fun clearFontSizePercentForFontId(context: Context, gameKey: String?, fontId: String) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        updateEntryLocked(context, key, fontId) { it.remove(KEY_FONT_SIZE) }
        if (GameModifierBridge.getFontScalePercent(context, key) != GameModifierBridge.DEFAULT_FONT_SCALE_PCT) {
            GameModifierBridge.setFontScalePercent(context, key, GameModifierBridge.DEFAULT_FONT_SCALE_PCT)
        }
    }

    fun clearFontSizePercent(context: Context, gameKey: String?) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        clearFontSizePercentForFontId(context, key, fontId(context, key))
    }

    fun setLetterSpacingPercentForFontId(context: Context, gameKey: String?, fontId: String, pct: Int) {
        val clamped = GameModifierBridge.clampLetterSpacing(pct)
        updateEntryForFontId(context, gameKey, fontId) { it.put(KEY_LETTER_SPACING, clamped) }
    }

    fun setLetterSpacingPercent(context: Context, gameKey: String?, pct: Int) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        setLetterSpacingPercentForFontId(context, key, fontId(context, key), pct)
    }

    fun clearLetterSpacingPercentForFontId(context: Context, gameKey: String?, fontId: String) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        updateEntryLocked(context, key, fontId) { it.remove(KEY_LETTER_SPACING) }
        if (GameModifierBridge.getLetterSpacingPercent(context, key) != GameModifierBridge.DEFAULT_LETTER_SPACING_PCT) {
            GameModifierBridge.setLetterSpacingPercent(context, key, GameModifierBridge.DEFAULT_LETTER_SPACING_PCT)
        }
    }

    fun clearLetterSpacingPercent(context: Context, gameKey: String?) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        clearLetterSpacingPercentForFontId(context, key, fontId(context, key))
    }

    fun setLineSpacingPercentForFontId(context: Context, gameKey: String?, fontId: String, pct: Int) {
        val clamped = clampLineSpacing(pct)
        updateEntryForFontId(context, gameKey, fontId) { it.put(KEY_LINE_SPACING, clamped) }
    }

    fun setLineSpacingPercent(context: Context, gameKey: String?, pct: Int) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        setLineSpacingPercentForFontId(context, key, fontId(context, key), pct)
    }

    fun clearLineSpacingPercentForFontId(context: Context, gameKey: String?, fontId: String) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        updateEntryLocked(context, key, fontId) { it.remove(KEY_LINE_SPACING) }
    }

    fun clearLineSpacingPercent(context: Context, gameKey: String?) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        clearLineSpacingPercentForFontId(context, key, fontId(context, key))
    }

    fun setOverflowGuardForFontId(context: Context, gameKey: String?, fontId: String, enabled: Boolean) {
        updateEntryForFontId(context, gameKey, fontId) { it.put(KEY_OVERFLOW_GUARD, enabled) }
    }

    fun setOverflowGuard(context: Context, gameKey: String?, enabled: Boolean) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        setOverflowGuardForFontId(context, key, fontId(context, key), enabled)
    }

    @Synchronized
    private fun removeEntryLocked(context: Context, key: String, fontId: String) {
        val entries = readEntriesLocked(context)
        if (entries.remove(entryKey(key, fontId)) != null) {
            writeEntriesLocked(context, entries)
        }
    }

    /** Removes every override of [fontId] for this game. */
    fun resetForFontId(context: Context, gameKey: String?, fontId: String) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        removeEntryLocked(context, key, fontId)
        // Older builds (and the in-game modifier dialog) store the font size / letter
        // spacing per game instead of per font. Clear both in a single atomic update so the
        // fallback cannot mask the reset without redundant JSON write cycles.
        GameModifierBridge.resetLegacyFontOverrides(context, key)
    }

    /** Removes every override of the font currently selected for this game. */
    fun reset(context: Context, gameKey: String?) {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return
        resetForFontId(context, key, fontId(context, key))
    }

    fun effectiveFontSizePercentForFontId(context: Context, gameKey: String?, fontId: String): Int {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return GameModifierBridge.DEFAULT_FONT_SCALE_PCT
        return getValuesForFontId(context, key, fontId).fontSizePercent
            ?: GameModifierBridge.getFontScalePercent(context, key)
    }

    fun effectiveFontSizePercentForPath(context: Context, gameKey: String?, fontPath: String?): Int =
        effectiveFontSizePercentForFontId(context, gameKey, fontIdForPath(context, fontPath))

    fun effectiveFontSizePercent(context: Context, gameKey: String?): Int {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return GameModifierBridge.DEFAULT_FONT_SCALE_PCT
        return effectiveFontSizePercentForFontId(context, key, fontId(context, key))
    }

    fun effectiveLetterSpacingPercentForFontId(context: Context, gameKey: String?, fontId: String): Int {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return GameModifierBridge.DEFAULT_LETTER_SPACING_PCT
        return getValuesForFontId(context, key, fontId).letterSpacingPercent
            ?: GameModifierBridge.getLetterSpacingPercent(context, key)
    }

    fun effectiveLetterSpacingPercentForPath(context: Context, gameKey: String?, fontPath: String?): Int =
        effectiveLetterSpacingPercentForFontId(context, gameKey, fontIdForPath(context, fontPath))

    fun effectiveLetterSpacingPercent(context: Context, gameKey: String?): Int {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return GameModifierBridge.DEFAULT_LETTER_SPACING_PCT
        return effectiveLetterSpacingPercentForFontId(context, key, fontId(context, key))
    }

    fun effectiveLineSpacingPercentForFontId(context: Context, gameKey: String?, fontId: String): Int {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return DEFAULT_LINE_SPACING_PCT
        return getValuesForFontId(context, key, fontId).lineSpacingPercent ?: DEFAULT_LINE_SPACING_PCT
    }

    fun effectiveLineSpacingPercentForPath(context: Context, gameKey: String?, fontPath: String?): Int =
        effectiveLineSpacingPercentForFontId(context, gameKey, fontIdForPath(context, fontPath))

    fun effectiveLineSpacingPercent(context: Context, gameKey: String?): Int {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return DEFAULT_LINE_SPACING_PCT
        return effectiveLineSpacingPercentForFontId(context, key, fontId(context, key))
    }

    fun effectiveOverflowGuardForFontId(context: Context, gameKey: String?, fontId: String): Boolean {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return true
        return getValuesForFontId(context, key, fontId).overflowGuard ?: true
    }

    fun effectiveOverflowGuardForPath(context: Context, gameKey: String?, fontPath: String?): Boolean =
        effectiveOverflowGuardForFontId(context, gameKey, fontIdForPath(context, fontPath))

    fun effectiveOverflowGuard(context: Context, gameKey: String?): Boolean {
        val key = GameModifierBridge.normalizeUiScaleGameKey(gameKey) ?: return true
        return effectiveOverflowGuardForFontId(context, key, fontId(context, key))
    }
}
