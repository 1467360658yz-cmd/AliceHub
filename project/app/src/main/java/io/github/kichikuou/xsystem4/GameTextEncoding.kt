package io.github.kichikuou.xsystem4

import android.content.Context
import java.io.File
import java.util.Locale

object GameTextEncoding {
    private const val PREFS_NAME = "alicehub_settings"
    private const val KEY_PREFIX = "hub_game_text_encoding_"

    const val AUTO = ""
    const val SJIS = "sjis"
    const val GBK = "gbk"
    const val UTF8 = "utf8"

    @JvmStatic
    fun normalize(raw: String?): String {
        return when (raw?.trim()?.lowercase(Locale.ROOT)) {
            "sjis", "shift_jis", "shift-jis", "cp932" -> SJIS
            "gbk", "gb2312", "gb18030", "cp936" -> GBK
            "utf8", "utf-8" -> UTF8
            else -> AUTO
        }
    }

    @JvmStatic
    fun runningMarkerValue(raw: String?): String {
        return normalize(raw).ifEmpty { "auto" }
    }

    private fun prefKey(gameDir: File): String = KEY_PREFIX + gameDir.absolutePath

    @JvmStatic
    fun get(context: Context, gameDir: File): String {
        return normalize(
            context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
                .getString(prefKey(gameDir), null)
        )
    }

    @JvmStatic
    fun set(context: Context, gameDir: File, encoding: String?) {
        val normalized = normalize(encoding)
        val editor = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE).edit()
        val key = prefKey(gameDir)
        if (normalized.isEmpty()) {
            editor.remove(key)
        } else {
            editor.putString(key, normalized)
        }
        editor.apply()
    }

    @JvmStatic
    fun clear(context: Context, gameDir: File) {
        set(context, gameDir, null)
    }

    @JvmStatic
    fun labelRes(encoding: String?): Int {
        return when (normalize(encoding)) {
            SJIS -> R.string.hub_text_encoding_sjis
            GBK -> R.string.hub_text_encoding_gbk
            UTF8 -> R.string.hub_text_encoding_utf8
            else -> R.string.hub_text_encoding_auto
        }
    }

    @JvmStatic
    fun applySystem4Args(baseArgs: List<String>, encoding: String?): Array<String> {
        val normalized = normalize(encoding)
        if (normalized.isEmpty()) return baseArgs.toTypedArray()
        val out = ArrayList<String>(baseArgs.size + 2)
        if (baseArgs.isNotEmpty()) {
            out.addAll(baseArgs.subList(0, baseArgs.size - 1))
            out.add("--encoding")
            out.add(normalized)
            out.add(baseArgs.last())
        }
        return out.toTypedArray()
    }

    @JvmStatic
    fun applySystem35Args(baseArgs: List<String>, encoding: String?): Array<String> {
        val normalized = normalize(encoding)
        if (normalized.isEmpty()) return baseArgs.toTypedArray()
        val out = ArrayList<String>(baseArgs.size + 2)
        out.addAll(baseArgs)
        out.add("-encoding")
        out.add(normalized)
        return out.toTypedArray()
    }
}
