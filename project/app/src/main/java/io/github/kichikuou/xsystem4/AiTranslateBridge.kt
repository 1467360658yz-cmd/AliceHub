package io.github.kichikuou.xsystem4

/**
 * JNI bridge for live dialogue capture (overlay mode) and synchronous in-place text
 * injection (inject mode) across all three engines on Android:
 * - libxsystem4.so (System 4.x VM `_MSG` hook)
 * - libxsystem35.so (System 3.x `texthook` / `msg_putMessage` hook)
 * - libsystem3.so (System 1-3 `texthook` / `NACT::message` hook)
 *
 * Payloads are transferred as raw UTF-8 byte arrays rather than JNI Modified UTF-8
 * strings so astral codepoints never trigger CheckJNI failures.
 */
internal object AiTranslateBridge {
    const val KIND_LINE = 'L'
    const val KIND_FLUSH = 'F'

    data class CapturedChunk(
        val kind: Char,
        val text: String
    )

    data class CapturedBatch(
        val latestSeq: Long,
        val chunks: List<CapturedChunk>
    )

    interface InjectTranslator {
        /**
         * Called synchronously on the native engine thread (`SDLThread`) when in-place
         * injection mode is active. Return the translated UTF-8 string, or null to keep
         * the engine's original text.
         */
        fun translateForInject(sourceUtf8: String, cacheOnly: Boolean): String?

        /**
         * Prefetches or batch-translates a list of upcoming/menu UTF-8 strings into the
         * shared translation cache in a single API call. When [blocking] is false, work
         * runs asynchronously in the background and returns immediately.
         */
        fun prefetchBatchForInject(sourcesUtf8: List<String>, blocking: Boolean) {}
    }

    @Volatile
    private var injectTranslator: InjectTranslator? = null

    fun setInjectTranslator(translator: InjectTranslator?) {
        injectTranslator = translator
    }

    @JvmStatic
    external fun nativeSetTextCaptureEnabled(enabled: Boolean)

    @JvmStatic
    external fun nativePollCapturedText(afterSeq: Long): ByteArray?

    @JvmStatic
    external fun nativeSetInjectEnabled(enabled: Boolean)

    fun setCaptureEnabled(enabled: Boolean): Boolean = try {
        nativeSetTextCaptureEnabled(enabled)
        true
    } catch (_: Throwable) {
        false
    }

    fun setInjectEnabled(enabled: Boolean): Boolean = try {
        nativeSetInjectEnabled(enabled)
        true
    } catch (_: Throwable) {
        false
    }

    /**
     * Invoked from native C/C++ on `SDLThread` via JNI when in-place injection is active.
     */
    @JvmStatic
    fun translateForInject(utf8Bytes: ByteArray?, cacheOnly: Boolean): ByteArray? {
        if (utf8Bytes == null || utf8Bytes.isEmpty()) return null
        val handler = injectTranslator ?: return null
        val source = try {
            utf8Bytes.toString(Charsets.UTF_8)
        } catch (_: Throwable) {
            return null
        }
        val translated = try {
            handler.translateForInject(source, cacheOnly)
        } catch (_: Throwable) {
            null
        } ?: return null
        if (translated.isBlank()) return null
        return translated.toByteArray(Charsets.UTF_8)
    }

    /**
     * Invoked from native C/C++ via JNI to batch-translate menu entries (blocking=true)
     * or asynchronously prefetch upcoming dialogue lines (blocking=false).
     * Items in [payloadUtf8] are separated by ASCII Record Separator (0x1E).
     */
    @JvmStatic
    fun prefetchBatchForInject(payloadUtf8: ByteArray?, blocking: Boolean) {
        if (payloadUtf8 == null || payloadUtf8.isEmpty()) return
        val handler = injectTranslator ?: return
        val items = try {
            payloadUtf8.toString(Charsets.UTF_8)
                .split('\u001E')
                .map { it.trim() }
                .filter { it.isNotEmpty() }
        } catch (_: Throwable) {
            return
        }
        if (items.isEmpty()) return
        try {
            handler.prefetchBatchForInject(items, blocking)
        } catch (_: Throwable) {
        }
    }

    fun pollCapturedText(afterSeq: Long): CapturedBatch? {
        val raw = try {
            nativePollCapturedText(afterSeq)
        } catch (_: Throwable) {
            null
        } ?: return null
        return parseCapturedPayload(raw)
    }

    fun parseCapturedPayload(bytes: ByteArray): CapturedBatch? {
        if (bytes.isEmpty()) return null
        val text = bytes.toString(Charsets.UTF_8)
        val nl = text.indexOf('\n')
        if (nl <= 0) return null
        val seq = text.substring(0, nl).trim().toLongOrNull() ?: return null
        if (nl + 1 >= text.length) {
            return CapturedBatch(seq, emptyList())
        }
        val body = text.substring(nl + 1)
        val chunks = ArrayList<CapturedChunk>()
        for (record in body.split('\u001E')) {
            if (record.length < 3 || record[1] != '\t') continue
            val kind = record[0]
            val content = record.substring(2).trim()
            if (content.isNotEmpty()) {
                chunks.add(CapturedChunk(kind, content))
            }
        }
        return CapturedBatch(seq, chunks)
    }
}
